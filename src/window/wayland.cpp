// Windows on Wayland, speaking its protocol directly.
//
// A message is the id of an object, the size of the message and the number of a
// request or event, then the arguments. The numbers are the positions in
// wayland.xml, xdg-shell.xml, xdg-decoration-unstable-v1.xml, cursor-shape-v1.xml and
// text-input-unstable-v3.xml.
#ifdef __linux__
#include "window/base.h"
#include "window/connection.h"
#include "window/keymap.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <iterator>
#include <stdexcept>
#include <string_view>
#include <unistd.h>
#include <utility>

namespace gesso::window {
namespace {

using Id = std::uint32_t; // of an object; 0 is none

constexpr std::uint32_t format_xrgb = 1, format_xbgr = 0x34324258;
constexpr std::uint32_t format_xr24 = 0x34325258; // the first one, as graphics drivers call it

std::string socket_path() {
    const char *name = std::getenv("WAYLAND_DISPLAY"), *directory = std::getenv("XDG_RUNTIME_DIR");
    if (name[0] == '/') return name;
    if (!directory) throw std::runtime_error("Wayland: XDG_RUNTIME_DIR is not set");
    return std::string(directory) + "/" + name;
}

// The arguments of an event.
class Arguments {
public:
    Arguments(const std::uint8_t *data, std::size_t size) : data_(data), end_(data + size) {}
    std::uint32_t word() {
        std::uint32_t v = 0;
        if (end_ - data_ >= 4) std::memcpy(&v, data_, 4), data_ += 4;
        return v;
    }
    int number() { return static_cast<int>(word()); }
    float fixed() { return static_cast<float>(number()) / 256; }
    std::string_view string() { // its size counts the 0 at the end
        std::size_t size = word(), padded = (size + 3) / 4 * 4;
        if (size == 0 || padded > static_cast<std::size_t>(end_ - data_)) return {};
        std::string_view s(reinterpret_cast<const char *>(data_), size - 1);
        data_ += padded;
        return s;
    }

    std::string_view array() { // of bytes
        std::size_t size = word(), padded = (size + 3) / 4 * 4;
        if (padded > static_cast<std::size_t>(end_ - data_)) return {};
        std::string_view s(reinterpret_cast<const char *>(data_), size);
        data_ += padded;
        return s;
    }

private:
    const std::uint8_t *data_, *end_;
};

// What texts on the clipboard are called, the best name first.
constexpr std::string_view text_types[] = {"text/plain;charset=utf-8", "UTF8_STRING", "text/plain"};

class Wayland : public Base {
public:
    void set_title(const std::string &title) override {
        request(toplevel_, 2, title.substr(0, 1000));
        connection_.flush();
    }
    void set_cursor(Cursor cursor) override {
        if (cursor == cursor_now_) return;
        cursor_now_ = cursor;
        if (over_window_) show_cursor();
        connection_.flush();
    }
    void set_text_input(std::optional<Rect> cursor) override {
        if (cursor == std::nullopt ? !text_cursor_ : text_cursor_ && cursor->corner == text_cursor_->corner && cursor->size == text_cursor_->size) return;
        const bool changes = cursor.has_value() != text_cursor_.has_value();
        text_cursor_ = cursor;
        if (types_here_) tell_method(changes);
        connection_.flush();
    }
    void wake() override { connection_.wake(); }
    std::vector<int> files() const override { return {connection_.socket(), connection_.waker()}; }
    double idle_for() const override {
        return repeating_ ? std::max(std::chrono::duration<double>(next_repeat_ - Clock::now()).count(), 0.0) : 1e9;
    }

    explicit Wayland(const WindowOptions &options)
        : connection_(socket_path()), logical_width_(options.width), logical_height_(options.height) {
        request(display_, 1, registry_ = new_id()); // wl_display.get_registry
        Id sync = sync_ = new_id();
        request(display_, 0, sync); // wl_display.sync: answered after all globals
        while (sync_ == sync && !closed_) receive(1e9);
        if (compositor_version_ < 4 || !shm_ || !shell_)
            throw std::runtime_error("Wayland: the compositor lacks wl_compositor 4, wl_shm or xdg_wm_base");

        request(compositor_, 0, surface_ = new_id());              // wl_compositor.create_surface
        request(shell_, 2, shell_surface_ = new_id(), surface_);   // xdg_wm_base.get_xdg_surface
        request(shell_surface_, 1, toplevel_ = new_id());          // xdg_surface.get_toplevel
        set_title(options.title);
        request(toplevel_, 3, options.app_id.substr(0, 1000));     // set_app_id
        if (decorations_) {                                        // else there is no title bar
            Id decoration = new_id();
            request(decorations_, 1, decoration, toplevel_);       // get_toplevel_decoration
            request(decoration, 1, 2u);                            // set_mode: by the server
        }
        request(surface_, 6); // commit: asks for the size
        connection_.flush();
    }

private:
    struct Buffer {
        Id id = 0;
        int width = 0, height = 0;
        bool busy = false; // the compositor still reads it
        std::unique_ptr<SharedMemory> memory;
    };

    struct Output {
        std::uint32_t name; // in the registry
        Id id;
        int scale = 1;
        bool entered = false;
    };

    struct Source { // a text that this window has put on the clipboard
        Id id;
        std::string text;
    };
    struct Offer { // what another program has there, or drags over the window
        Id id;
        std::size_t type = std::size(text_types); // the best one, or none
    };

    // Requests.

    Id new_id() {
        if (free_ids_.empty()) return next_id_++;
        Id id = free_ids_.back();
        free_ids_.pop_back();
        return id;
    }
    void put(std::uint32_t v) { message_.push_back(v); }
    void put(int v) { message_.push_back(static_cast<std::uint32_t>(v)); }
    void put(std::string_view s) {
        put(static_cast<std::uint32_t>(s.size() + 1));
        std::size_t at = message_.size();
        message_.resize(at + s.size() / 4 + 1);
        std::memcpy(&message_[at], s.data(), s.size());
    }
    template <class... Args> void write(Id object, std::uint32_t number, const Args &...args) {
        message_.assign({object, 0});
        (put(args), ...);
        message_[1] = static_cast<std::uint32_t>(message_.size() * 4) << 16 | number;
    }
    template <class... Args> void request(Id object, std::uint32_t number, const Args &...args) {
        write(object, number, args...);
        connection_.send(message_.data(), message_.size() * 4);
    }

    // wl_registry.bind
    Id bind(std::uint32_t name, std::string_view interface, std::uint32_t version) {
        Id id = new_id();
        request(registry_, 0, name, interface, version, id);
        return id;
    }

    // Events.

    void receive(double seconds) override {
        connection_.flush();
        if (repeating_) seconds = std::clamp(std::chrono::duration<double>(next_repeat_ - Clock::now()).count(), 0.0, seconds);
        connection_.receive(seconds);
        if (connection_.take_woken()) woken_ = true;
        while (connection_.size() >= 8) {
            std::uint32_t head[2];
            std::memcpy(head, connection_.data(), 8);
            std::size_t size = head[1] >> 16;
            if (size < 8) throw std::runtime_error("Wayland: invalid message");
            if (connection_.size() < size) break;
            handle(head[0], head[1] & 0xffff, Arguments(connection_.data() + 8, size - 8));
            connection_.consume(size);
        }
        repeat_key();
        if (connection_.closed()) closed_ = true;
        connection_.flush();
    }

    void handle(Id object, std::uint32_t event, Arguments args) {
        if (object == display_) {
            if (event == 0) { // error
                args.word(), args.word();
                throw std::runtime_error("Wayland: " + std::string(args.string()));
            }
            free_ids_.push_back(args.word()); // delete_id
        } else if (object == registry_) {
            if (event == 0) {
                std::uint32_t name = args.word();
                std::string_view interface = args.string();
                global(name, interface, args.word());
            } else { // global_remove
                std::uint32_t name = args.word();
                std::erase_if(outputs_, [&](const Output &o) { return o.name == name; });
                scale_from_outputs();
            }
        } else if (object == sync_) {
            sync_ = 0;
        } else if (object == shm_) {
            if (args.word() == format_xbgr) has_xbgr_ = true;
        } else if (object == shell_) {
            request(shell_, 3, args.word()); // ping, pong
        } else if (object == toplevel_) {
            if (event == 0) { // configure; 0 leaves the size to the window
                int width = args.number(), height = args.number();
                if (width > 0) logical_width_ = width;
                if (height > 0) logical_height_ = height;
            } else if (event == 1) user_closes();
        } else if (object == shell_surface_) {
            configure_ = args.word();
            ready_ = true;
            update_size();
            if (!size_pending()) acknowledge();
        } else if (object == surface_) {
            if (event < 2) { // enter and leave: whether the window is on this output
                Id id = args.word();
                for (Output &o : outputs_)
                    if (o.id == id) o.entered = event == 0;
                scale_from_outputs();
            } else if (event == 2) set_scale(args.number()); // preferred_buffer_scale
        } else if (object == frame_callback_) {
            frame_callback_ = 0;
            waiting_ = false;
        } else if (object == seat_) {
            if (event == 0) seat_capabilities(args.word());
        } else if (object == pointer_) {
            pointer_event(event, args);
        } else if (object == keyboard_) {
            keyboard_event(event, args);
        } else if (object == text_input_) {
            text_input_event(event, args);
        } else if (object == data_device_) {
            data_device_event(event, args);
        } else if (object == gpu_feedback_) {
            gpu_event(event, args);
        } else if (object == introduced_) {
            introduced_ = 0;
            accepted_ = event == 0 ? args.word() : 0; // created, or failed
        } else {
            for (Offer &o : offers_)
                if (object == o.id && event == 0) {
                    auto type = std::find(std::begin(text_types), std::end(text_types), args.string());
                    o.type = std::min(o.type, static_cast<std::size_t>(type - std::begin(text_types)));
                }
            auto source = std::find_if(sources_.begin(), sources_.end(), [&](const Source &s) { return s.id == object; });
            if (source != sources_.end()) {
                if (event == 1) { // send
                    if (int file = connection_.take_file(); file >= 0) write_pipe(file, source->text);
                } else if (event == 2) { // cancelled: there is something else on the clipboard
                    request(object, 1);  // destroy
                    sources_.erase(source);
                }
            }
            for (Output &o : outputs_)
                if (object == o.id && event == 3) o.scale = args.number(), scale_from_outputs();
            for (Buffer &b : buffers_)
                if (object == b.id) b.busy = false; // release
            for (Slot &s : slots_)
                if (object == s.id) s.busy = false;
        }
    }

    void global(std::uint32_t name, std::string_view interface, std::uint32_t version) {
        if (interface == "wl_compositor") {
            compositor_version_ = std::min(version, 6u);
            compositor_ = bind(name, interface, compositor_version_);
        } else if (interface == "wl_shm") shm_ = bind(name, interface, 1);
        else if (interface == "xdg_wm_base") shell_ = bind(name, interface, 1);
        else if (interface == "zxdg_decoration_manager_v1") decorations_ = bind(name, interface, 1);
        else if (interface == "wp_cursor_shape_manager_v1") cursors_ = bind(name, interface, 1);
        else if (interface == "wl_output" && version >= 2) outputs_.push_back({name, bind(name, interface, 2)});
        else if (interface == "wl_seat" && !seat_) {
            seat_version_ = std::min(version, 5u); // each version adds events
            seat_ = bind(name, interface, seat_version_);
        } else if (interface == "zwp_linux_dmabuf_v1" && version >= 4) { // before, it does not say which GPU it uses
            shared_images_ = bind(name, interface, 4);
            request(shared_images_, 2, gpu_feedback_ = new_id()); // get_default_feedback
        } else if (interface == "wl_data_device_manager") data_devices_ = bind(name, interface, 1);
        else if (interface == "zwp_text_input_manager_v3") text_inputs_ = bind(name, interface, 1);
        if (seat_ && text_inputs_ && !text_input_) request(text_inputs_, 1, text_input_ = new_id(), seat_);
        if (seat_ && data_devices_ && !data_device_) request(data_devices_, 1, data_device_ = new_id(), seat_);
    }

    void seat_capabilities(std::uint32_t capabilities) {
        bool has_pointer = capabilities & 1, has_keyboard = capabilities & 2;
        if (has_pointer && !pointer_) {
            request(seat_, 0, pointer_ = new_id());
            if (cursors_) request(cursors_, 1, cursor_ = new_id(), pointer_);
        } else if (!has_pointer && pointer_) {
            if (cursor_) request(cursor_, 0);
            if (seat_version_ >= 3) request(pointer_, 1);
            pointer_ = cursor_ = 0;
            over_window_ = false;
        }
        if (has_keyboard && !keyboard_) request(seat_, 1, keyboard_ = new_id());
        else if (!has_keyboard && keyboard_) {
            if (seat_version_ >= 3) request(keyboard_, 0);
            keyboard_ = 0;
            keyboard_left();
        }
    }

    void keyboard_event(std::uint32_t event, Arguments args) {
        if (event == 0) { // keymap
            bool is_text = args.word() == 1;
            int file = connection_.take_file();
            std::string layout(is_text ? args.word() : 0, ' ');
            std::size_t size = 0;
            for (ssize_t n = 1; n > 0; size += static_cast<std::size_t>(n))
                n = std::max<ssize_t>(pread(file, layout.data() + size, layout.size() - size, static_cast<off_t>(size)), 0);
            if (file >= 0) close(file);
            keymap_ = Keymap::parse(std::string_view(layout).substr(0, std::min(size, layout.find('\0'))));
        } else if (event == 1) serial_ = args.word(), focus(true); // enter
        else if (event == 2) keyboard_left();
        else if (event == 3) { // key
            serial_ = args.word(), args.word();
            int code = args.number();
            bool down = args.word() != 0;
            if (down) type(code);
            else key(code, false);
            if (down && keymap_.repeats(x11_number(code)) && repeats_per_second_ > 0) {
                repeating_ = code;
                next_repeat_ = Clock::now() + std::chrono::milliseconds(repeat_delay_);
            } else if (!down && code == repeating_) repeating_ = 0;
        } else if (event == 4) { // modifiers: held, until the next key, and locked
            args.word();
            mods_ = args.word();
            mods_ |= args.word();
            mods_ |= args.word();
            group_ = args.word();
        } else if (event == 5) repeats_per_second_ = args.number(), repeat_delay_ = args.number();
    }
    void keyboard_left() {
        repeating_ = 0;
        composer_.reset();
        release_keys();
        focus(false);
    }
    static std::size_t x11_number(int code) { return static_cast<std::size_t>(code) + 8; }
    void type(int code) {
        key(code, true, keymap_.shortcut(x11_number(code), group_));
        text(composer_.add(keymap_.typed(x11_number(code), mods_, group_)));
    }

    // The input method. All that it sends belongs together until `done`, and so does what it is
    // told until the commit.
    void tell_method(bool changes) {
        if (changes) request(text_input_, text_cursor_ ? 1 : 2); // enable or disable
        if (text_cursor_) {
            const float s = scale();
            request(text_input_, 5, 0u, 0u); // set_content_type: normal text
            request(text_input_, 6, static_cast<int>(text_cursor_->corner.x / s), static_cast<int>(text_cursor_->corner.y / s),
                    std::max(static_cast<int>(text_cursor_->size.x / s), 1), std::max(static_cast<int>(text_cursor_->size.y / s), 1)); // set_cursor_rectangle
        } else composition("", -1);
        request(text_input_, 7); // commit
    }
    void text_input_event(std::uint32_t event, Arguments args) {
        if (event == 0) { // enter
            types_here_ = true;
            if (text_cursor_) tell_method(true);
        } else if (event == 1) { // leave
            if (text_cursor_) request(text_input_, 2), request(text_input_, 7);
            types_here_ = false;
            composition("", -1);
        } else if (event == 2) { // preedit_string
            composed_ = args.string();
            composed_cursor_ = args.number();
        } else if (event == 3) finished_ = args.string(); // commit_string
        else if (event == 5 && text_cursor_) {            // done
            if (!finished_.empty()) composition("", -1), text(finished_);
            composition(composed_, composed_cursor_);
        }
        if (event == 5) composed_.clear(), finished_.clear(), composed_cursor_ = -1;
    }

    // Wayland leaves it to programs to repeat a key that is held.
    void repeat_key() {
        Clock::time_point now = Clock::now();
        for (int i = 0; repeating_ && next_repeat_ <= now; i++) {
            type(repeating_);
            next_repeat_ += std::chrono::microseconds(1000000 / repeats_per_second_);
            if (i == 5) next_repeat_ = std::max(next_repeat_, now); // the program was too slow for the rest
        }
    }

    void pointer_event(std::uint32_t event, Arguments args) {
        if (event == 0) { // enter: the window has to choose the cursor each time
            pointer_serial_ = args.word();
            args.word();
            over_window_ = true;
            show_cursor();
            move_pointer(args);
        } else if (event == 1) { // leave
            over_window_ = false;
            pointer_left();
        } else if (event == 2) {
            args.word();
            move_pointer(args);
        } else if (event == 3) {
            serial_ = args.word(), args.word();
            std::uint32_t code = args.word();
            constexpr Button buttons[] = {Button::left, Button::right, Button::middle, Button::back, Button::forward};
            if (code >= 0x110 && code < 0x115) button(buttons[code - 0x110], args.word() != 0);
        } else if (event == 4) { // axis
            args.word();
            float &axis = args.word() ? smooth_.x : smooth_.y;
            axis += args.fixed() / 10; // the usual length of a step
            if (seat_version_ < 5) end_scroll();
        } else if (event == 8) { // axis_discrete: the exact steps, sent in addition
            float &axis = args.word() ? steps_.x : steps_.y;
            axis += static_cast<float>(args.number());
        } else if (event == 5) end_scroll(); // frame: the end of what belongs together
    }

    void show_cursor() {
        constexpr std::uint32_t shapes[] = {1, 9, 4, 8, 13, 26, 27, 29, 28, 6, 15}; // by the order of Cursor
        if (cursor_now_ == Cursor::hidden) request(pointer_, 0, pointer_serial_, 0u, 0, 0); // set_cursor: nothing
        else if (cursor_) request(cursor_, 1, pointer_serial_, shapes[static_cast<std::size_t>(cursor_now_)]);
    }

    void move_pointer(Arguments args) {
        float x = args.fixed(), y = args.fixed();
        pointer_moved(Vec2{x, y} * scale());
    }

    void end_scroll() {
        scroll({steps_.x != 0 ? steps_.x : smooth_.x, steps_.y != 0 ? steps_.y : smooth_.y});
        steps_ = smooth_ = {};
    }

    // The clipboard. Programs offer texts, and send them through a pipe if somebody wants them.

    void set_clipboard(const std::string &text) override {
        if (!data_device_) return;
        Id id = new_id();
        request(data_devices_, 0, id);                                       // create_data_source
        for (std::string_view type : text_types) request(id, 0, type);       // offer
        request(data_device_, 1, id, serial_);                               // set_selection
        sources_.push_back({id, text}); // the one before is cancelled
        connection_.flush();
    }

    std::string read_clipboard() override {
        receive(0);
        if (!sources_.empty()) return sources_.back().text;
        auto offer = std::find_if(offers_.begin(), offers_.end(), [this](const Offer &o) { return o.id == selection_; });
        int ends[2];
        if (offer == offers_.end() || offer->type == std::size(text_types) || pipe2(ends, O_CLOEXEC)) return {};
        write(offer->id, 1, text_types[offer->type]); // receive; its file is not among the arguments
        connection_.send(message_.data(), message_.size() * 4, {ends[1]});
        close(ends[1]);
        return read_pipe(ends[0]);
    }

    void data_device_event(std::uint32_t event, Arguments args) {
        if (event == 0) offers_.push_back({args.word()}); // data_offer: its types come next, then what it is for
        else if (event == 1) {                            // enter: something is dragged, which has no use here
            for (int i = 0; i < 4; i++) args.word();
            dragged_ = args.word();
        } else if (event == 5) selection_ = args.word(); // what is on the clipboard
        else if (event == 2 || event == 4) dragged_ = 0;  // leave and drop
        if (event == 0 || event == 3) return;
        std::erase_if(offers_, [this](const Offer &o) {
            bool old = o.id != selection_ && o.id != dragged_;
            if (old) request(o.id, 2); // destroy
            return old;
        });
    }

    // The size. The compositor must hear that its last wish has been seen before
    // the first frame that fulfills it, but not before a frame that does not.

    void set_scale(int scale) {
        pixels_per_unit_ = std::max(scale, 1);
        update_size();
    }
    // For compositors that do not say which scale they prefer.
    void scale_from_outputs() {
        if (compositor_version_ >= 6) return;
        int scale = 1;
        for (const Output &o : outputs_)
            if (o.entered) scale = std::max(scale, o.scale);
        set_scale(scale);
    }
    void update_size() {
        scale_ = static_cast<float>(pixels_per_unit_);
        width_ = logical_width_ * pixels_per_unit_;
        height_ = logical_height_ * pixels_per_unit_;
    }
    bool size_pending() { return width_ != frame().width || height_ != frame().height; }
    void acknowledge() {
        if (configure_) request(shell_surface_, 4, configure_);
        configure_ = 0;
    }
    void size_applied() override { acknowledge(); }

    // Frames.

    void show(int width, int height, const Draw &draw) override {
        Buffer *buffer = nullptr;
        while (!buffer) {
            for (Buffer &b : buffers_)
                if (!b.busy) buffer = &b;
            if (!buffer) receive(1e9);
            if (closed_) return;
        }
        if (buffer->width != width || buffer->height != height) create(*buffer, width, height);
        draw(buffer->memory->pixels(), !has_xbgr_);
        buffer->busy = true;
        attach(buffer->id, width, height);
    }

    void attach(Id buffer, int width, int height) {
        request(surface_, 8, static_cast<int>(scale()));           // set_buffer_scale
        request(surface_, 1, buffer, 0, 0);                        // attach
        request(surface_, 9, 0, 0, width, height);     // damage_buffer
        request(surface_, 3, frame_callback_ = new_id());          // frame
        request(surface_, 6);                                      // commit
        connection_.flush();
    }

    // Frames that stay on the GPU.

    // What the compositor's GPU is, and what it understands: lists of formats and arrangements
    // for some device each, as places in a table.
    void gpu_event(std::uint32_t event, Arguments args) {
        auto device = [&] {
            std::uint64_t v = 0;
            std::string_view bytes = args.array();
            std::memcpy(&v, bytes.data(), std::min(bytes.size(), sizeof v));
            return v;
        };
        if (event == 0) gpu_ = std::exchange(next_gpu_, {}), gpu_known_ = true; // done
        else if (event == 1) {                               // format_table
            int file = connection_.take_file();
            gpu_formats_.resize(args.word() / sizeof(GpuFormat));
            ssize_t n = pread(file, gpu_formats_.data(), gpu_formats_.size() * sizeof(GpuFormat), 0);
            gpu_formats_.resize(static_cast<std::size_t>(std::max<ssize_t>(n, 0)) / sizeof(GpuFormat));
            if (file >= 0) close(file);
        } else if (event == 2) next_gpu_.device = device();
        else if (event == 3) { // tranche_done: the end of a list
            if (list_device_ == next_gpu_.device)
                for (std::uint16_t i : list_)
                    if (i < gpu_formats_.size() && gpu_formats_[i].format == format_xr24) next_gpu_.modifiers.push_back(gpu_formats_[i].modifier);
            list_.clear();
        } else if (event == 4) list_device_ = device();
        else if (event == 5) { // tranche_formats
            std::string_view bytes = args.array();
            list_.resize(bytes.size() / 2);
            std::memcpy(list_.data(), bytes.data(), list_.size() * 2);
        }
    }

    const DisplayGpu *display_gpu() override {
        while (gpu_feedback_ && !gpu_known_ && !closed_) receive(1e9); // right after the start
        return gpu_.device ? &gpu_ : nullptr;
    }

    bool introduce(Slot &slot) override {
        const SharedImage &image = *slot.image;
        Id params = new_id();
        request(shared_images_, 1, params); // create_params
        for (std::size_t i = 0; i < image.planes.size(); i++) {
            const SharedImage::Plane &p = image.planes[i];
            write(params, 1, static_cast<std::uint32_t>(i), p.offset, p.stride, static_cast<std::uint32_t>(image.modifier >> 32),
                  static_cast<std::uint32_t>(image.modifier)); // add; its file is not among the arguments
            connection_.send(message_.data(), message_.size() * 4, {p.file});
        }
        request(params, 2, image.width, image.height, format_xr24, 0u); // create
        introduced_ = params;
        while (introduced_ && !closed_) receive(1e9);
        request(params, 0); // destroy
        slot.id = std::exchange(accepted_, 0);
        return slot.id != 0;
    }
    void forget(Slot &slot) override { request(slot.id, 0); } // destroy
    void show(Slot &slot) override { attach(slot.id, slot.image->width, slot.image->height); }

    void create(Buffer &buffer, int width, int height) {
        if (buffer.id) request(buffer.id, 0); // destroy
        int bytes = width * height * 4;
        buffer.memory = std::make_unique<SharedMemory>(static_cast<std::size_t>(bytes));
        buffer.width = width, buffer.height = height;
        Id pool = new_id();
        write(shm_, 0, pool, bytes); // create_pool; its file is not among the arguments
        connection_.send(message_.data(), message_.size() * 4, {buffer.memory->file()});
        buffer.id = new_id();
        request(pool, 0, buffer.id, 0, width, height, width * 4, has_xbgr_ ? format_xbgr : format_xrgb);
        request(pool, 1); // destroy; the buffer keeps the memory
    }

    Connection connection_;
    std::vector<std::uint32_t> message_;

    struct GpuFormat {
        std::uint32_t format, unused;
        std::uint64_t modifier;
    };
    Id shared_images_ = 0, gpu_feedback_ = 0, introduced_ = 0, accepted_ = 0;
    std::vector<GpuFormat> gpu_formats_;
    bool gpu_known_ = false;
    DisplayGpu gpu_, next_gpu_; // the latter while its description arrives
    std::uint64_t list_device_ = 0;
    std::vector<std::uint16_t> list_;
    std::vector<Id> free_ids_;
    Id next_id_ = 2;

    static constexpr Id display_ = 1;
    Id registry_ = 0, sync_ = 0, compositor_ = 0, shm_ = 0, shell_ = 0, decorations_ = 0, cursors_ = 0, seat_ = 0;
    Id surface_ = 0, shell_surface_ = 0, toplevel_ = 0, frame_callback_ = 0;
    Id pointer_ = 0, cursor_ = 0, keyboard_ = 0;
    Id data_devices_ = 0, data_device_ = 0, selection_ = 0, dragged_ = 0;
    Id text_inputs_ = 0, text_input_ = 0;
    std::optional<Rect> text_cursor_;
    bool types_here_ = false; // whether the input method belongs to this window now
    std::string composed_, finished_; // until `done`
    int composed_cursor_ = -1;
    std::vector<Source> sources_; // the last one is on the clipboard, if there is any
    std::vector<Offer> offers_;
    std::uint32_t serial_ = 0; // of the last key or button
    std::uint32_t pointer_serial_ = 0; // of when the pointer came
    bool over_window_ = false;
    Cursor cursor_now_ = Cursor::arrow;
    using Clock = std::chrono::steady_clock;
    Keymap keymap_;
    Composer composer_;
    std::uint32_t mods_ = 0, group_ = 0;
    int repeating_ = 0; // the key that is held
    Clock::time_point next_repeat_;
    int repeats_per_second_ = 25, repeat_delay_ = 600; // until the compositor tells
    std::uint32_t compositor_version_ = 0, seat_version_ = 0;
    std::uint32_t configure_ = 0; // the size that has not been acknowledged yet
    int logical_width_, logical_height_;
    int pixels_per_unit_ = 1;
    bool has_xbgr_ = false; // the format of images, which can then be copied as they are
    Vec2 steps_, smooth_;   // of scrolling, since the last frame of the pointer
    Buffer buffers_[2];
    std::vector<Output> outputs_;
};

} // namespace

std::unique_ptr<Window> open_wayland(const WindowOptions &options) { return std::make_unique<Wayland>(options); }

} // namespace gesso::window
#endif

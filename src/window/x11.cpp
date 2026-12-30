// Windows on X11, speaking its protocol directly, with the extensions MIT-SHM,
// for shared memory, and Present, to show frames in step with the screen. All
// local X servers have had both since 2013.
#ifdef __linux__
#include "window/base.h"
#include "window/connection.h"
#include "window/keymap.h"
#include "window/xim.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string_view>
#include <unistd.h>
#include <utility>

namespace gesso::window {
namespace {

using Id = std::uint32_t;
using Bytes = std::vector<std::uint8_t>;

template <class T> T read(const std::uint8_t *from) {
    T v;
    std::memcpy(&v, from, sizeof v);
    return v;
}
std::uint16_t read16(const std::uint8_t *p) { return read<std::uint16_t>(p); }
std::uint32_t read32(const std::uint8_t *p) { return read<std::uint32_t>(p); }

// A request: its number, a byte whose meaning depends on it, the length, and the rest.
class Request {
public:
    Request(int number, int detail = 0) { u8(number).u8(detail).u16(0); }
    Request &u8(int v) { return add(static_cast<std::uint8_t>(v)); }
    Request &u16(int v) { return add(static_cast<std::uint16_t>(v)); }
    Request &u32(std::uint32_t v) { return add(v); }
    Request &u64(std::uint64_t v) { return add(v); }
    Request &text(std::string_view s) { // padded to a multiple of 4
        bytes_.insert(bytes_.end(), s.begin(), s.end());
        bytes_.resize((bytes_.size() + 3) / 4 * 4);
        return *this;
    }
    const Bytes &finish() {
        auto words = static_cast<std::uint16_t>(bytes_.size() / 4);
        std::memcpy(&bytes_[2], &words, sizeof words);
        return bytes_;
    }

private:
    template <class T> Request &add(T v) {
        bytes_.resize(bytes_.size() + sizeof v);
        std::memcpy(bytes_.data() + bytes_.size() - sizeof v, &v, sizeof v);
        return *this;
    }
    Bytes bytes_;
};

// The number in [unix]:NUMBER[.SCREEN]
std::string display_number() {
    std::string_view name = std::getenv("DISPLAY");
    std::size_t colon = name.rfind(':');
    std::string_view host = name.substr(0, colon);
    if (colon == name.npos || (!host.empty() && host != "unix"))
        throw std::runtime_error("X11: DISPLAY=" + std::string(name) + " is not a local display");
    std::string_view number = name.substr(colon + 1);
    return std::string(number.substr(0, number.find('.')));
}

// The secret that shows the server that this user may connect, or nothing.
std::string cookie(const std::string &display) {
    std::string path;
    if (const char *file = std::getenv("XAUTHORITY")) path = file;
    else if (const char *home = std::getenv("HOME")) path = std::string(home) + "/.Xauthority";
    std::ifstream file(path, std::ios::binary);
    std::string data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    char host[256] = {};
    gethostname(host, sizeof host - 1);

    // Entries of a family (256: this machine by name, 65535: any) and four
    // strings, all numbers with the high byte first.
    std::size_t at = 0;
    auto number = [&]() -> std::size_t {
        if (at + 2 > data.size()) return at = data.size(), 0;
        at += 2;
        return static_cast<std::size_t>(static_cast<std::uint8_t>(data[at - 2]) << 8 | static_cast<std::uint8_t>(data[at - 1]));
    };
    auto string = [&] {
        std::size_t size = number();
        std::string s = data.substr(at, size);
        at = std::min(data.size(), at + size);
        return s;
    };
    while (at < data.size()) {
        std::size_t family = number();
        std::string address = string(), for_display = string(), name = string(), secret = string();
        if ((family == 65535 || (family == 256 && address == host)) &&
            (for_display.empty() || for_display == display) && name == "MIT-MAGIC-COOKIE-1")
            return secret;
    }
    return {};
}

class X11 : public Base, Xim::Link {
public:
    void set_title(const std::string &title) override {
        constexpr Id string_type = 31, wm_name = 39;
        property(window_, wm_name, string_type, title);
        property(window_, net_name_, utf8_, title);
        connection_.flush();
    }

    // The arrow is that of the server, which has the theme of the user. The others are in a font that
    // every server has.
    void set_cursor(Cursor cursor) override {
        if (cursor == cursor_now_) return;
        cursor_now_ = cursor;
        const auto i = static_cast<std::size_t>(cursor);
        if (cursor != Cursor::arrow && !cursors_[i]) cursors_[i] = make_cursor(cursor);
        send(Request(2).u32(window_).u32(1 << 14).u32(cursors_[i])); // ChangeWindowAttributes
        connection_.flush();
    }

    void set_text_input(std::optional<Rect> cursor) override {
        std::optional<std::array<std::int16_t, 2>> below; // where the suggestions can begin
        if (cursor) below = {static_cast<std::int16_t>(cursor->corner.x), static_cast<std::int16_t>(cursor->corner.y + cursor->size.y)};
        method_.set_cursor(below);
        connection_.flush();
    }
    double idle_for() const override { return method_.idle_for(); }

    void wake() override { connection_.wake(); }
    std::vector<int> files() const override { return {connection_.socket(), connection_.waker()}; }

    X11(const WindowOptions &options, const std::string &display) : connection_("/tmp/.X11-unix/X" + display) {
        width_ = options.width, height_ = options.height;
        set_up(cookie(display));
        shm_ = extension("MIT-SHM");
        present_ = extension("Present");
        Bytes version = reply(Request(shm_, 0));
        if (read16(&version[8]) == 1 && read16(&version[10]) < 2) throw std::runtime_error("X11: MIT-SHM is older than 1.2");
        reply(Request(present_, 0).u32(1).u32(0)); // the version has to be asked for
        set_up_keyboard();

        // Only the border and the colors of this visual are needed, not those of the screen.
        Id colormap = new_id();
        send(Request(78, 0).u32(colormap).u32(root_).u32(visual_));  // CreateColormap
        window_ = new_id();
        method_.set_window(window_);
        constexpr std::uint32_t border = 1 << 3, gravity = 1 << 4, events = 1 << 11, colors = 1 << 13;
        constexpr std::uint32_t keys = 1 | 2, buttons = 4 | 8, motion = 1 << 6, crossing = 1 << 4 | 1 << 5, exposure = 1 << 15,
                                focus = 1 << 21;
        send(Request(1, 24).u32(window_).u32(root_).u16(0).u16(0).u16(width_).u16(height_).u16(0).u16(1).u32(visual_)
                 .u32(border | gravity | events | colors)
                 .u32(0).u32(1 /* keep the top left when the size changes */)
                 .u32(keys | buttons | motion | crossing | exposure | structure | focus | properties).u32(colormap)); // CreateWindow
        gc_ = new_id();
        send(Request(55).u32(gc_).u32(window_).u32(0));                       // CreateGC
        send(Request(present_, 3).u32(new_id()).u32(window_).u32(2 | 4));     // SelectInput: CompleteNotify, IdleNotify

        constexpr Id string_type = 31, wm_class = 67;
        clipboard_ = atom("CLIPBOARD");
        targets_ = atom("TARGETS");
        utf8_ = atom("UTF8_STRING");
        plain_text_ = atom("text/plain;charset=utf-8");
        in_parts_ = atom("INCR");
        delete_window_ = atom("WM_DELETE_WINDOW");
        net_name_ = atom("_NET_WM_NAME");
        set_title(options.title);
        property(window_, wm_class, string_type, options.app_id + '\0' + options.app_id + '\0');
        property(window_, atom("WM_PROTOCOLS"), atom_type, std::vector{delete_window_});
        send(Request(8).u32(window_)); // MapWindow
        connection_.flush();
    }

private:
    Id new_id() { return id_base_ + next_id_++; }

    // Requests are numbered, and answers name the number.
    void send(Request &request, const std::vector<int> &files = {}) {
        const Bytes &bytes = request.finish();
        if (files.empty()) connection_.send(bytes.data(), bytes.size());
        else connection_.send(bytes.data(), bytes.size(), files);
        sequence_++;
    }
    void send(Request &&request, const std::vector<int> &files = {}) { send(request, files); }

    // Sends a request and waits for its answer; events that arrive before are handled.
    Bytes reply(Request &request) {
        send(request);
        answer_.clear();
        while (answer_.empty()) {
            receive(1e9);
            if (closed_) throw std::runtime_error("X11: the server closed the connection");
        }
        return answer_;
    }
    Bytes reply(Request &&request) { return reply(request); }

    // Whether the server accepts a request that has no answer. If it does have one, that is in
    // answer_ afterwards.
    bool accepts(Request &request, const std::vector<int> &files = {}, bool has_answer = false) {
        send(request, files);
        may_fail_ = sequence_;
        answer_.clear();
        while (has_answer && answer_.empty() && may_fail_) {
            receive(1e9);
            if (closed_) throw std::runtime_error("X11: the server closed the connection");
        }
        if (!has_answer) reply(Request(43)); // GetInputFocus: anything that is answered after that
        return std::exchange(may_fail_, 0) != 0;
    }

    void need(std::size_t size) {
        while (connection_.size() < size) {
            if (connection_.closed()) throw std::runtime_error("X11: the server closed the connection");
            connection_.receive(1e9);
        }
    }

    void set_up(const std::string &secret) {
        std::string_view method = secret.empty() ? "" : "MIT-MAGIC-COOKIE-1";
        Bytes hello = Request('l') // the low byte comes first
                          .u16(0).u16(static_cast<int>(method.size())).u16(static_cast<int>(secret.size())).u16(0)
                          .text(method).text(secret).finish();
        hello[2] = 11, hello[3] = 0; // the version instead of a length
        connection_.send(hello.data(), hello.size());
        connection_.flush();
        need(8);
        std::size_t size = 8 + read16(connection_.data() + 6) * std::size_t{4};
        need(size);
        const std::uint8_t *p = connection_.data();
        if (p[0] != 1) throw std::runtime_error("X11: " + std::string(reinterpret_cast<const char *>(p + 8), p[0] ? size - 8 : p[1]));
        id_base_ = read32(p + 12), id_mask_ = read32(p + 16);
        std::size_t vendor = read16(p + 24), formats = p[29];
        find_visual(p + 40 + (vendor + 3) / 4 * 4 + formats * 8);
        connection_.consume(size);
    }

    // Finds colors with 8 bits each on the first screen, whatever it uses itself.
    void find_visual(const std::uint8_t *screen) {
        root_ = read32(screen);
        const std::uint8_t *p = screen + 40;
        for (int depths = screen[39]; depths > 0; depths--) {
            int depth = p[0], visuals = read16(p + 2);
            p += 8;
            for (; visuals > 0; visuals--, p += 24) {
                std::uint32_t red = read32(p + 8), green = read32(p + 12), blue = read32(p + 16);
                bool direct = red == 0xff && blue == 0xff0000, swapped = red == 0xff0000 && blue == 0xff;
                if (visual_ || depth != 24 || p[4] != 4 /* TrueColor */ || green != 0xff00 || !(direct || swapped)) continue;
                visual_ = read32(p);
                swapped_ = swapped;
            }
        }
        if (!visual_) throw std::runtime_error("X11: the screen has no 24-bit colors");
    }

    int extension(std::string_view name, bool required = true, int *first_event = nullptr) {
        Bytes r = reply(Request(98).u16(static_cast<int>(name.size())).u16(0).text(name)); // QueryExtension
        if (!r[8] && required) throw std::runtime_error("X11: the server lacks the extension " + std::string(name));
        if (first_event) *first_event = r[10];
        return r[8] ? r[9] : 0;
    }

    Id atom(std::string_view name) override {
        return read32(&reply(Request(16).u16(static_cast<int>(name.size())).u16(0).text(name))[8]); // InternAtom
    }

    void property(Id window, Id name, Id type, std::string_view value) { // ChangeProperty
        send(Request(18).u32(window).u32(name).u32(type).u32(8).u32(static_cast<std::uint32_t>(value.size())).text(value));
    }
    void property(Id window, Id name, Id type, const std::vector<std::uint32_t> &values) {
        Request request(18);
        request.u32(window).u32(name).u32(type).u32(32).u32(static_cast<std::uint32_t>(values.size()));
        for (std::uint32_t v : values) request.u32(v);
        send(request);
    }

    // Without this extension, which every server has, nothing can be typed.
    void set_up_keyboard() {
        xkb_ = extension("XKEYBOARD", false, &xkb_event_);
        if (!xkb_) return;
        reply(Request(xkb_, 0).u16(1).u16(0)); // UseExtension
        // A key that is held normally looks as if it were released and pressed again
        // all the time. With this, there are no releases.
        reply(Request(xkb_, 21).u16(core_keyboard).u16(0).u32(1).u32(1).u32(0).u32(0).u32(0)); // PerClientFlags
        constexpr int changes = 1 | 2; // another keyboard, or another layout
        send(Request(xkb_, 1).u16(core_keyboard).u16(changes).u16(0).u16(changes).u16(0).u16(0)); // SelectEvents
        ask_for_keymap();
    }
    void ask_for_keymap() { // the answer is handled when it comes
        constexpr int types = 1, symbols = 2;
        send(Request(xkb_, 8).u16(core_keyboard).u16(types | symbols).u16(0).u32(0).u32(0).u16(0).u32(0).u16(0).u16(0)); // GetMap
        keymap_sequence_ = sequence_;
    }

    void receive(double seconds) override {
        connection_.flush();
        connection_.receive(std::min(seconds, method_.idle_for()));
        if (connection_.take_woken()) woken_ = true;
        while (connection_.size() >= 32) {
            const std::uint8_t *p = connection_.data();
            int type = p[0] & 127; // the high bit marks events from other programs
            std::size_t size = 32;
            if (type == 1 || type == 35) size += read32(p + 4) * std::size_t{4}; // answers and new kinds of events
            if (connection_.size() < size) break;
            if (type == 0) error(p);
            else if (type == 1) {
                if (keymap_sequence_ && read16(p + 2) == (keymap_sequence_ & 0xffff)) {
                    keymap_ = Keymap::read(p, size);
                    keymap_sequence_ = 0;
                } else if (!fetches_.empty() && read16(p + 2) == (fetches_.front() & 0xffff)) {
                    fetches_.pop_front();
                    method_.fetched(p + 32, std::min<std::size_t>(read32(p + 16), size - 32));
                } else if (read16(p + 2) == (sequence_ & 0xffff)) answer_.assign(p, p + size);
            } else event(type, p);
            connection_.consume(size);
        }
        if (connection_.closed()) closed_ = true;
        method_.give_up_if_late();
        connection_.flush();
    }

    // For the input method.
    Id owner(Id selection) override { return read32(&reply(Request(23).u32(selection))[8]); } // GetSelectionOwner
    std::vector<Id> atoms_of_root(Id name) override {
        Bytes r = reply(Request(20, 0).u32(root_).u32(name).u32(atom_type).u32(0).u32(1024)); // GetProperty
        std::vector<Id> all(r[1] == 32 ? read32(&r[16]) : 0);
        for (std::size_t i = 0; i < all.size(); i++) all[i] = read32(&r[32 + 4 * i]);
        return all;
    }
    void message(Id to, Id type, int format, const std::array<std::uint8_t, 20> &data) override {
        Request request(25); // SendEvent: ClientMessage
        request.u32(to).u32(0).u8(33).u8(format).u16(0).u32(to).u32(type);
        for (std::uint8_t byte : data) request.u8(byte);
        send(request);
    }
    void append(Id window, Id name, const Bytes &data) override {
        constexpr Id string_type = 31;
        send(Request(18, 2).u32(window).u32(name).u32(string_type).u32(8).u32(static_cast<std::uint32_t>(data.size()))
                 .text({reinterpret_cast<const char *>(data.data()), data.size()})); // ChangeProperty
    }
    void fetch(Id name) override {
        send(Request(20, 1).u32(window_).u32(name).u32(0).u32(0).u32(0x1fffffff)); // GetProperty, which deletes it
        fetches_.push_back(sequence_);
    }
    void watch(Id window) override { watch(window, structure); }
    void key(const Xim::KeyEvent &event) override { key_event(event.data()); }
    void typed(const std::string &s) override { text(s); }
    void composed(const std::string &s, int cursor) override { composition(s, cursor); }

    void key_event(const std::uint8_t *p) {
        const int code = p[1] - 8; // X11 adds 8 to the numbers of Linux
        if (code < 0) return;      // from an input method
        if ((p[0] & 127) == 3) return Base::key(code, false);
        std::uint32_t state = read16(p + 28); // modifiers, mouse buttons, and the group
        Base::key(code, true, keymap_.shortcut(p[1], state >> 13 & 3));
        text(composer_.add(keymap_.typed(p[1], state & 0xff, state >> 13 & 3)));
    }

    void error(const std::uint8_t *p) {
        // A program that asked for the clipboard may have gone before it got the answer.
        if (may_fail_ && read16(p + 2) == (may_fail_ & 0xffff)) return void(may_fail_ = 0);
        constexpr int bad_window = 3;
        if (p[1] == bad_window && (read32(p + 4) & ~id_mask_) != id_base_) return;
        throw std::runtime_error("X11: error " + std::to_string(p[1]) + " for request " + std::to_string(p[10]) + "." +
                                 std::to_string(read16(p + 8)));
    }

    void event(int type, const std::uint8_t *p) {
        auto position = [&] {
            return Vec2{static_cast<float>(read<std::int16_t>(p + 24)), static_cast<float>(read<std::int16_t>(p + 26))};
        };
        if (xkb_ && type == xkb_event_) {
            if (p[1] < 2) ask_for_keymap();
            return;
        }
        switch (type) {
        case 2: // KeyPress
        case 3: // KeyRelease
            if (!method_.filter(read<Xim::KeyEvent>(p))) key_event(p);
            break;
        case 4: // ButtonPress
        case 5: // ButtonRelease
            pointer_moved(position());
            mouse_button(p[1], type == 4);
            break;
        case 6: // MotionNotify
            pointer_moved(position());
            break;
        case 7: // EnterNotify
            pointer_moved(position());
            break;
        case 8: // LeaveNotify
            pointer_left();
            break;
        case 9:  // FocusIn
        case 10: // FocusOut
            if (type == 10) {
                release_keys();
                composer_.reset();
            }
            // Not while a window manager has the keyboard for a moment, or if it is only the pointer.
            if ((p[8] == 0 || p[8] == 3) && p[1] < 5) focus(type == 9), method_.focus(type == 9);
            break;
        case 12: // Expose: a part has to be drawn again, and the last frame is still there
            if (read16(p + 16) == 0 && shown_ && !waiting_) present_pixmap(shown_, 0, copy);
            break;
        case 17: // DestroyNotify
            std::erase_if(transfers_, [&](const Transfer &t) { return t.window == read32(p + 8); });
            method_.gone(read32(p + 8));
            break;
        case 19: // MapNotify; other windows tell this too while they get the clipboard
            if (read32(p + 4) == window_) ready_ = true;
            break;
        case 22: // ConfigureNotify
            if (read32(p + 4) == window_) width_ = read16(p + 20), height_ = read16(p + 22);
            break;
        case 28: // PropertyNotify
            if (p[16] == 0) part_arrived_ |= read32(p + 4) == window_ && read32(p + 8) == pasted_;
            else send_part(read32(p + 4), read32(p + 8));
            break;
        case 29: { // SelectionClear: another program has the clipboard now
            // Unless this window has taken it again since. The event has the lower half of the
            // number of the last request before it.
            std::uint32_t after = sequence_ - static_cast<std::uint16_t>(sequence_ - read16(p + 2));
            if (static_cast<std::int32_t>(after - copy_sequence_) >= 0) copied_.reset();
            break;
        }
        case 30: // SelectionRequest
            send_clipboard(p);
            break;
        case 31: // SelectionNotify: the answer to ConvertSelection
            if (read32(p + 20) == pasted_ || read32(p + 20) == 0) answered_ = true, refused_ = read32(p + 20) == 0;
            break;
        case 33: // ClientMessage
            if (!method_.message(read32(p + 8), p[1], p + 12) && read32(p + 12) == delete_window_) user_closes();
            break;
        case 35: // of Present
            if (read16(p + 8) == 1 && read32(p + 20) == serial_) waiting_ = false; // CompleteNotify
            if (read16(p + 8) == 2) // IdleNotify
                for (Slot &s : slots_)
                    if (s.id == read32(p + 24)) s.busy = false;
            break;
        }
    }

    void mouse_button(int number, bool down) {
        constexpr Button buttons[] = {Button::left, Button::middle, Button::right};
        if (number >= 1 && number <= 3) button(buttons[number - 1], down);
        else if (number == 8 || number == 9) button(number == 8 ? Button::back : Button::forward, down);
        else if (number >= 4 && number <= 7 && down) { // the wheel
            constexpr Vec2 steps[] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};
            scroll(steps[number - 4]);
        }
    }

    Id make_cursor(Cursor cursor) {
        Id id = new_id();
        if (cursor == Cursor::hidden) {
            Id nothing = new_id(), gc = new_id();
            send(Request(53, 1).u32(nothing).u32(window_).u16(1).u16(1));       // CreatePixmap
            send(Request(55).u32(gc).u32(nothing).u32(1 << 2).u32(0));         // CreateGC, for the color 0
            send(Request(70).u32(nothing).u32(gc).u16(0).u16(0).u16(1).u16(1)); // PolyFillRectangle
            send(Request(93).u32(id).u32(nothing).u32(nothing).u32(0).u32(0).u32(0).u32(0)); // CreateCursor
            send(Request(60).u32(gc));      // FreeGC
            send(Request(54).u32(nothing)); // FreePixmap
            return id;
        }
        if (!cursor_font_) {
            cursor_font_ = new_id();
            send(Request(45).u32(cursor_font_).u16(6).u16(0).text("cursor")); // OpenFont
        }
        // By the order of Cursor. The sign after each one is its mask.
        constexpr int signs[] = {68, 152, 60, 34, 52, 108, 116, 14, 12, 150, 24};
        int sign = signs[static_cast<std::size_t>(cursor)];
        send(Request(94).u32(id).u32(cursor_font_).u32(cursor_font_).u16(sign).u16(sign + 1)
                 .u16(0).u16(0).u16(0).u16(0xffff).u16(0xffff).u16(0xffff)); // CreateGlyphCursor, black on white
        return id;
    }

    // The clipboard. The server only knows which window owns it. That one is asked for the text,
    // and sets it as a property of the window that asked. Long texts come in parts, each after
    // the one before has been deleted.

    void set_clipboard(const std::string &text) override {
        copied_ = std::make_shared<const std::string>(text);
        send(Request(22).u32(window_).u32(clipboard_).u32(0)); // SetSelectionOwner
        copy_sequence_ = sequence_;
        connection_.flush();
    }

    std::string read_clipboard() override {
        Id owner = read32(&reply(Request(23).u32(clipboard_))[8]); // GetSelectionOwner
        if (owner == window_ && copied_) return *copied_;
        if (!owner) return {};
        // Another property if an answer may still come to an earlier question.
        pasted_ = atom("GESSO_CLIPBOARD_" + std::to_string(given_up_));
        answered_ = false;
        send(Request(24).u32(window_).u32(clipboard_).u32(utf8_).u32(pasted_).u32(0)); // ConvertSelection
        if (!wait_for(answered_)) return given_up_++, std::string();
        if (refused_) return {};
        part_arrived_ = false;
        auto [type, text] = take_pasted();
        if (type != in_parts_) return text;
        text.clear();
        while (wait_for(part_arrived_)) {
            part_arrived_ = false;
            std::string part = take_pasted().second;
            if (part.empty()) return text;
            text += part;
        }
        return given_up_++, std::string();
    }

    // Handles events until this is true, or for a second.
    bool wait_for(const bool &happened) {
        using Clock = std::chrono::steady_clock;
        Clock::time_point end = Clock::now() + std::chrono::seconds(1);
        while (!happened && !closed_) {
            double left = std::chrono::duration<double>(end - Clock::now()).count();
            if (!(left > 0)) break;
            receive(left);
        }
        return happened;
    }

    // The type and the value of the property, which is deleted.
    std::pair<Id, std::string> take_pasted() {
        Bytes r = reply(Request(20, 1).u32(window_).u32(pasted_).u32(0).u32(0).u32(0x1fffffff)); // GetProperty
        std::size_t size = std::min<std::size_t>(read32(&r[16]) * std::size_t{r[1]} / 8, r.size() - 32);
        return {read32(&r[8]), std::string(r.begin() + 32, r.begin() + 32 + static_cast<std::ptrdiff_t>(size))};
    }

    void send_clipboard(const std::uint8_t *p) {
        Id window = read32(p + 12), selection = read32(p + 16), target = read32(p + 20), name = read32(p + 24);
        if (!name) name = target; // from old programs
        if (!copied_ || selection != clipboard_) name = 0;
        else if (target == targets_) property(window, name, atom_type, std::vector{targets_, utf8_, plain_text_});
        else if (target != utf8_ && target != plain_text_) name = 0;
        else if (copied_->size() <= part_size) property(window, name, target, *copied_);
        else {
            std::erase_if(transfers_, [&](const Transfer &t) { return t.window == window && t.property == name; });
            transfers_.push_back({window, name, target, copied_});
            watch(window, structure | properties); // for when it deletes a part, or closes
            property(window, name, in_parts_, std::vector{static_cast<std::uint32_t>(copied_->size())});
        }
        send(Request(25).u32(window).u32(0).u8(31).u8(0).u16(0).u32(read32(p + 4)).u32(window).u32(selection)
                 .u32(target).u32(name).u64(0)); // SendEvent: SelectionNotify, without a property if there is no text
    }

    void send_part(Id window, Id name) {
        auto transfer = std::find_if(transfers_.begin(), transfers_.end(),
                                     [&](const Transfer &t) { return t.window == window && t.property == name; });
        if (transfer == transfers_.end()) return;
        std::string_view part = std::string_view(*transfer->text).substr(transfer->done, part_size);
        property(window, name, transfer->type, part);
        transfer->done += part.size();
        if (!part.empty()) return; // an empty one is the end
        transfers_.erase(transfer);
        if (std::none_of(transfers_.begin(), transfers_.end(), [&](const Transfer &t) { return t.window == window; })) watch(window, 0);
    }
    void watch(Id window, std::uint32_t events) { // ChangeWindowAttributes
        send(Request(2).u32(window).u32(1 << 11).u32(events));
    }

    // A frame is copied into the shared memory, from there into a pixmap, and from
    // there to the window when the screen is ready.
    void show(int width, int height, const Draw &draw) override {
        if (!pixmap_ || width != pixmap_width_ || height != pixmap_height_) create(width, height);
        draw(memory_->pixels(), swapped_);
        constexpr int whole_pixels = 2;
        send(Request(shm_, 3).u32(pixmap_).u32(gc_).u16(width).u16(height).u16(0).u16(0)
                 .u16(width).u16(height).u16(0).u16(0).u8(24).u8(whole_pixels).u8(0).u8(0)
                 .u32(segment_).u32(0)); // PutImage
        show_pixmap(pixmap_, copy); // so that the pixmap can be used again right after
    }

    void show_pixmap(Id pixmap, std::uint32_t options) {
        serial_ = serial_ + 1 ? serial_ + 1 : 1;
        shown_ = pixmap;
        present_pixmap(pixmap, serial_, options);
        connection_.flush();
    }

    static constexpr std::uint32_t copy = 2;
    void present_pixmap(Id pixmap, std::uint32_t serial, std::uint32_t options) {
        send(Request(present_, 1).u32(window_).u32(pixmap).u32(serial).u32(0).u32(0).u16(0).u16(0)
                 .u32(0).u32(0).u32(0).u32(options).u32(0).u64(0).u64(0).u64(0));
    }

    void create(int width, int height) {
        if (pixmap_) {
            if (shown_ == pixmap_) shown_ = 0;
            send(Request(54).u32(pixmap_));        // FreePixmap
            send(Request(shm_, 2).u32(segment_)); // Detach
        }
        memory_ = std::make_unique<SharedMemory>(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
        pixmap_ = new_id(), segment_ = new_id();
        pixmap_width_ = width, pixmap_height_ = height;
        send(Request(53, 24).u32(pixmap_).u32(window_).u16(width).u16(height)); // CreatePixmap
        send(Request(shm_, 6).u32(segment_).u8(0).u8(0).u16(0), {memory_->file()}); // AttachFd
    }

    // Frames that stay on the GPU, with the extension DRI3.

    void set_up_sharing() {
        dri3_ = extension("DRI3", false);
        if (!dri3_) return;
        Bytes version = reply(Request(dri3_, 0).u32(1).u32(2)); // QueryVersion
        Request open(dri3_, 1);
        if (!accepts(open.u32(window_).u32(0), {}, true)) return; // Open: a file of the GPU
        int file = connection_.take_file();
        gpu_.device = device_number(("/proc/self/fd/" + std::to_string(file)).c_str());
        if (file >= 0) close(file);
        if (!swapped_ || (read32(&version[8]) == 1 && read32(&version[12]) < 2)) return;
        Request ask(dri3_, 6);
        if (!accepts(ask.u32(window_).u8(24).u8(32).u16(0), {}, true)) return; // GetSupportedModifiers
        std::size_t n = read32(&answer_[8]) + std::size_t{read32(&answer_[12])}; // for this window, and for the screen
        for (std::size_t i = 0; i < n && 40 + 8 * i <= answer_.size(); i++) gpu_.modifiers.push_back(read<std::uint64_t>(&answer_[32 + 8 * i]));
        gpu_.modifiers.push_back(0x00ffffffffffffff); // or whatever the driver knows about the image
    }

    const DisplayGpu *display_gpu() override {
        if (!std::exchange(asked_gpu_, true)) set_up_sharing();
        return gpu_.device ? &gpu_ : nullptr;
    }

    bool introduce(Slot &slot) override {
        const SharedImage &image = *slot.image;
        slot.id = new_id();
        Request request(dri3_, 7); // PixmapFromBuffers
        request.u32(slot.id).u32(window_).u8(static_cast<int>(image.planes.size())).u8(0).u16(0).u16(image.width).u16(image.height);
        std::vector<int> files;
        for (std::size_t i = 0; i < 4; i++) {
            bool exists = i < image.planes.size();
            request.u32(exists ? image.planes[i].stride : 0).u32(exists ? image.planes[i].offset : 0);
            if (exists) files.push_back(image.planes[i].file);
        }
        return accepts(request.u8(24).u8(32).u16(0).u64(image.modifier), files);
    }
    void forget(Slot &slot) override {
        if (shown_ == slot.id) shown_ = 0;
        send(Request(54).u32(slot.id)); // FreePixmap
    }
    void show(Slot &slot) override { show_pixmap(slot.id, 0); }

    Connection connection_;
    Bytes answer_;
    std::uint32_t may_fail_ = 0; // the number of a request whose error is not one; 0 once it came
    int dri3_ = 0;
    bool asked_gpu_ = false;
    DisplayGpu gpu_;
    Id shown_ = 0; // the last pixmap
    std::uint32_t sequence_ = 0, id_base_ = 0, id_mask_ = 0, next_id_ = 0;
    int shm_ = 0, present_ = 0, xkb_ = 0, xkb_event_ = 0;
    static constexpr int core_keyboard = 0x100;
    Keymap keymap_;
    std::uint32_t keymap_sequence_ = 0; // of the request for it, until the answer comes
    Composer composer_;
    Xim method_{*this};
    std::deque<std::uint32_t> fetches_; // the numbers of its requests for properties

    static constexpr Id atom_type = 4;
    static constexpr std::uint32_t structure = 1 << 17, properties = 1 << 22; // kinds of events
    static constexpr std::size_t part_size = 65536;                           // a request can have four times that
    struct Transfer {
        Id window, property, type;
        std::shared_ptr<const std::string> text;
        std::size_t done = 0;
    };
    Id clipboard_ = 0, targets_ = 0, utf8_ = 0, plain_text_ = 0, in_parts_ = 0;
    std::shared_ptr<const std::string> copied_; // while this window owns the clipboard
    std::uint32_t copy_sequence_ = 0;           // of the request that made it the owner
    std::vector<Transfer> transfers_;           // of long texts to other programs
    Id pasted_ = 0;                             // the property for the text from another program
    bool answered_ = false, refused_ = false, part_arrived_ = false;
    int given_up_ = 0;

    Id root_ = 0, visual_ = 0, window_ = 0, gc_ = 0, delete_window_ = 0, net_name_ = 0;
    Id cursor_font_ = 0, cursors_[static_cast<std::size_t>(Cursor::hidden) + 1] = {};
    Cursor cursor_now_ = Cursor::arrow;
    bool swapped_ = false; // the server wants blue where images have red
    std::unique_ptr<SharedMemory> memory_;
    Id segment_ = 0, pixmap_ = 0;
    int pixmap_width_ = 0, pixmap_height_ = 0;
    std::uint32_t serial_ = 0; // of the last frame
};

} // namespace

std::unique_ptr<Window> open_x11(const WindowOptions &options) {
    return std::make_unique<X11>(options, display_number());
}

} // namespace gesso::window
#endif

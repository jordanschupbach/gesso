#include "pixels.h"
#include "window/base.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace gesso {
namespace window {

static constexpr double forever = 1e9;

bool Base::next_frame() {
    receive(0);
    while (!closed_ && (!ready_ || waiting_)) receive(forever);
    return deliver();
}

bool Base::next_event(double seconds) {
    using Clock = std::chrono::steady_clock;
    Clock::time_point start = Clock::now();
    receive(0);
    while (!closed_ && (!ready_ || !pending())) {
        double left = seconds - std::chrono::duration<double>(Clock::now() - start).count();
        if (ready_ && !(left > 0)) break;
        receive(ready_ ? left : forever);
    }
    return deliver();
}

bool Base::deliver() {
    events_.clear();
    if (!closed_ && size_changed()) {
        frame_ = Image(width_, height_, rgb(0));
        frame_scale_ = scale_;
        size_applied();
        events_.push_back({Event::Type::resize});
    }
    events_.insert(events_.end(), incoming_.begin(), incoming_.end());
    incoming_.clear();
    woken_ = false;
    return !closed_;
}

void Base::present() {
    present([&](std::uint32_t *to, bool bgra) {
        if (bgra) copy_swapped(to, frame_.pixels.data(), static_cast<int>(frame_.pixels.size()));
        else std::memcpy(to, frame_.pixels.data(), frame_.pixels.size() * sizeof *to);
    });
}

void Base::present(const Draw &draw) {
    while (waiting_ && !closed_) receive(forever);
    if (closed_ || frame_.pixels.empty()) return;
    waiting_ = true;
    show(frame_.width, frame_.height, draw);
}

bool Base::present_shared(FrameSource &source) {
    shares_ = false;
    const DisplayGpu *gpu = refused_ == source.id() ? nullptr : display_gpu();
    if (!gpu || gpu->modifiers.empty() || !source.uses(gpu->device)) return false;
    while (waiting_ && !closed_) receive(forever);
    if (closed_ || frame_.pixels.empty()) return true;

    auto fits = [&](const Slot &s) {
        return s.image && s.image->renderer == source.id() && s.image->width == frame_.width && s.image->height == frame_.height;
    };
    Slot *slot = nullptr;
    while (!slot) {
        for (Slot &s : slots_)
            if (!s.busy && (!slot || fits(s))) slot = &s;
        if (!slot) receive(forever);
        if (closed_) return true;
    }
    if (!fits(*slot)) {
        if (slot->id) forget(*slot);
        *slot = {};
        slot->image = source.create(frame_.width, frame_.height, gpu->modifiers);
        if (!slot->image || !introduce(*slot)) {
            *slot = {};
            refused_ = source.id();
            return false;
        }
    }
    wait_until_unused(*slot->image);
    source.draw(*slot->image);
    waiting_ = slot->busy = shares_ = true;
    show(*slot);
    return true;
}

bool Base::present_on_surface(std::uint64_t renderer, const ShowOn &show) {
    shares_ = false;
    if (refused_ == renderer) return false;
    while (waiting_ && !closed_) receive(forever);
    if (closed_ || frame_.pixels.empty()) return true;
    std::shared_ptr<Surface> on = surface(renderer);
    if (!on || !show(on, frame_.width, frame_.height)) {
        refused_ = renderer;
        return false;
    }
    waiting_ = shares_ = true;
    surface_changed();
    return true;
}

bool present_on_surface(Window &window, std::uint64_t renderer, const ShowOn &show) {
    auto *base = dynamic_cast<Base *>(&window);
    return base && base->present_on_surface(renderer, show);
}

std::uint64_t display_device(Window &window) {
    auto *base = dynamic_cast<Base *>(&window);
    return base ? base->display_device() : 0;
}

bool present_shared(Window &window, FrameSource &source) {
    auto *base = dynamic_cast<Base *>(&window);
    return base && base->present_shared(source);
}

std::string Base::clipboard() {
    std::string text = read_clipboard(), result;
    for (std::size_t i = 0; i < text.size(); i++)
        if (text[i] != '\r' || i + 1 == text.size() || text[i + 1] != '\n') result += text[i];
    return result;
}

void Base::key(int code, bool down, char32_t shortcut) {
    auto i = static_cast<std::size_t>(code);
    if (i >= held_.size() || (!down && !held_[i])) return;
    Event::Type type = !down ? Event::Type::key_up : held_[i] ? Event::Type::key_repeat : Event::Type::key_down;
    held_[i] = down;
    incoming_.push_back({.type = type, .key = static_cast<Key>(code), .shortcut = down ? shortcut : 0});
}

void Base::text(std::string typed) {
    if (!typed.empty()) incoming_.push_back({.type = Event::Type::text, .text = std::move(typed)});
}

void Base::release_keys() {
    for (std::size_t i = 0; i < held_.size(); i++) key(static_cast<int>(i), false);
}

void Base::composition(std::string text, int cursor) {
    if (text.empty() && !composes_) return;
    composes_ = !text.empty();
    cursor = std::clamp(cursor, -1, static_cast<int>(text.size()));
    incoming_.push_back({.type = Event::Type::composition, .text = std::move(text), .cursor = cursor});
}
void Base::focus(bool now) {
    if (now == focused_) return;
    focused_ = now;
    incoming_.push_back({.type = now ? Event::Type::focus_in : Event::Type::focus_out});
}

void Base::pointer_left() {
    leaves_ = inside_ && buttons_;
    if (!inside_ || buttons_) return;
    inside_ = false;
    incoming_.push_back({.type = Event::Type::pointer_leave});
}

void Base::pointer_moved(Vec2 position) {
    if (position == position_ && inside_) return;
    inside_ = true;
    position_ = position;
    incoming_.push_back({.type = Event::Type::pointer_move, .position = position});
}

void Base::button(Button button, bool down) {
    incoming_.push_back({.type = down ? Event::Type::button_down : Event::Type::button_up,
                         .position = position_, .button = button});
    buttons_ = std::max(buttons_ + (down ? 1 : -1), 0);
    if (leaves_ && !buttons_) pointer_left();
}

void Base::scroll(Vec2 steps) {
    if (steps == Vec2{}) return;
    incoming_.push_back({.type = Event::Type::scroll, .position = position_, .scroll = steps});
}

void Base::user_closes() {
    if (asks_to_close_) incoming_.push_back({.type = Event::Type::close});
    else closed_ = true;
}

} // namespace window

std::unique_ptr<Window> open_window(const WindowOptions &options) {
#ifdef _WIN32
    return window::open_win32(options);
#elif defined __linux__
    auto given = [](const char *name) {
        const char *value = std::getenv(name);
        return value && *value;
    };
    std::string problem;
    if (given("WAYLAND_DISPLAY")) {
        try {
            return window::open_wayland(options);
        } catch (const std::runtime_error &e) {
            if (!given("DISPLAY")) throw;
            problem = std::string("; before that, ") + e.what();
        }
    }
    if (!given("DISPLAY")) throw std::runtime_error("no display: neither WAYLAND_DISPLAY nor DISPLAY is set");
    try {
        return window::open_x11(options);
    } catch (const std::runtime_error &e) {
        throw std::runtime_error(e.what() + problem);
    }
#else
    (void)options;
    throw std::runtime_error("windows are only supported on Linux and Windows so far");
#endif
}


void wait_for_any(const std::vector<Window *> &windows, double seconds) {
    std::vector<window::Base *> all;
    for (Window *w : windows)
        if (auto *base = dynamic_cast<window::Base *>(w)) all.push_back(base);
        else return; // it exists only in memory, and never lets anybody wait
#if defined _WIN32 || defined __linux__
    if (!all.empty()) window::wait_for_any(all, seconds);
#else
    (void)seconds;
#endif
}
} // namespace gesso

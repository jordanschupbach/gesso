// What windows have in common on all systems.
#pragma once
#include "gesso_window.h"
#include "window/shared.h"
#include <array>
#include <bitset>
#include <vector>

namespace gesso::window {

using Draw = std::function<void(std::uint32_t *pixels, bool bgra)>;

class Base : public Window {
public:
    bool next_frame() override;
    bool next_event(double seconds) override;
    const std::vector<Event> &events() const override { return events_; }
    Image &frame() override { return frame_; }
    void present() override;
    void present(const Draw &draw) override;
    float scale() const override { return frame_scale_; }
    std::string clipboard() override;
    bool ready() const override { return !waiting_; }
    void set_close_events(bool on) override { asks_to_close_ = on; }

    // For wait_for_any().
    bool pending() const { return closed_ || woken_ || !incoming_.empty() || (ready_ && size_changed()); }
    void look() { receive(0); }
    virtual std::vector<int> files() const { return {}; } // that can be read when there is something new
    virtual double idle_for() const { return 1e9; }       // seconds until it has something to do itself

    // The same as present() for renderers whose frames can stay on the GPU. If this one cannot
    // do that, it returns false and nothing has happened.
    bool present_shared(FrameSource &source);
    bool present_on_surface(std::uint64_t renderer, const ShowOn &show); // as in shared.h
    std::uint64_t display_device() { // as in shared.h
        const DisplayGpu *gpu = display_gpu();
        return gpu ? gpu->device : 0;
    }
    bool shares_frames() const { return shares_; } // whether that worked the last time

protected:
    // Sends what is waiting to be sent, waits for messages at most this long, and
    // handles them. It may return earlier, without any.
    virtual void receive(double seconds) = 0;
    // Lets draw write a frame of this size, and hands it to the display server, which
    // later sets waiting_ to false.
    virtual void show(int width, int height, const Draw &draw) = 0;
    // An image that the display server has too.
    struct Slot {
        std::shared_ptr<SharedImage> image;
        std::uint32_t id = 0; // that the server knows it by
        bool busy = false;    // the server still uses it
    };
    // The GPU of the server, or null if it cannot share images.
    virtual const DisplayGpu *display_gpu() { return nullptr; }
    virtual bool introduce(Slot &) { return false; } // tells the server about it; false if it refuses
    virtual void forget(Slot &) {}                   // the opposite
    virtual void show(Slot &) {}                     // as the other show()
    std::array<Slot, 3> slots_;
    // The surface for this renderer, or null if there is no such thing.
    virtual std::shared_ptr<Surface> surface(std::uint64_t) { return nullptr; }
    virtual void surface_changed() {} // there is a new frame on it

    // The text as it is, with any line ends.
    virtual std::string read_clipboard() = 0;
    // The frame now has the size that was asked for last.
    virtual void size_applied() {}

    void key(int code, bool down, char32_t shortcut = 0); // down again means that it repeats
    void text(std::string typed);  // nothing if empty
    void composition(std::string text, int cursor);
    void release_keys();           // when another window gets the keyboard
    void focus(bool now);
    void pointer_left(); // only counts once no button is down
    void pointer_moved(Vec2 position);
    void button(Button button, bool down);
    void scroll(Vec2 steps);
    void close(); // the user wants that

    // Set by the messages of the server:
    int width_ = 0, height_ = 0; // for the next frame, in pixels
    float scale_ = 1;            // the same
    bool ready_ = false;                     // whether the size is known
    bool waiting_ = false;                   // for the last frame to be shown
    bool closed_ = false;
    bool woken_ = false; // by wake()

private:
    bool size_changed() const { return width_ != frame_.width || height_ != frame_.height || scale_ != frame_scale_; }
    bool deliver();

    bool shares_ = false;
    std::uint64_t refused_ = 0; // the last source whose images the server did not take
    Image frame_{0, 0};
    float frame_scale_ = 1;
    std::vector<Event> events_, incoming_;
    Vec2 position_;
    bool inside_ = false, leaves_ = false, focused_ = false, composes_ = false, asks_to_close_ = false;
    int buttons_ = 0; // that are down
    std::bitset<768> held_;
};

// wait_for_any() for the windows of this system.
void wait_for_any(const std::vector<Base *> &windows, double seconds);

std::unique_ptr<Window> open_wayland(const WindowOptions &options);
std::unique_ptr<Window> open_x11(const WindowOptions &options);
std::unique_ptr<Window> open_win32(const WindowOptions &options);

} // namespace gesso::window

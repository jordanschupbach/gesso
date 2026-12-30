// Windows for gesso, on Windows and on Linux with Wayland or X11. A program that only writes
// files does not need this.
//
//     auto window = gesso::open_window({.title = "Hello"});
//     auto renderer = gesso::best_renderer(*window);
//     while (window->next_frame()) {
//         for (const gesso::Event &event : window->events()) ...
//         renderer->show(scene, gesso::rgb(0xffffff), *window);
//     }
#pragma once
#include "gesso.h"
#include <functional>
#include <string>

namespace gesso {

// Keys are places on the keyboard, named after what they are on a US keyboard:
// Key::q is left of Key::w, also where it is labelled A. That suits games; for
// shortcuts there is Event::shortcut, and for what the user types Event::Type::text.
// The numbers are those of Linux, and keys without a name here arrive too.
enum class Key : int {
    escape = 1, digit_1, digit_2, digit_3, digit_4, digit_5, digit_6, digit_7, digit_8, digit_9, digit_0,
    minus, equal, backspace, tab, q, w, e, r, t, y, u, i, o, p, left_bracket, right_bracket, enter, left_control,
    a, s, d, f, g, h, j, k, l, semicolon, apostrophe, grave, left_shift, backslash,
    z, x, c, v, b, n, m, comma, period, slash, right_shift, keypad_multiply, left_alt, space, caps_lock,
    f1, f2, f3, f4, f5, f6, f7, f8, f9, f10,
    f11 = 87, f12, keypad_enter = 96, right_control, keypad_divide, print_screen, right_alt,
    home = 102, up, page_up, left, right, end, down, page_down, insert, delete_ = 111,
    left_meta = 125, right_meta, menu,
};
enum class Button { left, middle, right, back, forward };

struct Event {
    enum class Type { resize, key_down, key_repeat, key_up, text, pointer_move, button_down, button_up, scroll };
    Type type;
    Vec2 position = {};           // of the pointer, for the last four types, in pixels of the frame
    Vec2 scroll = {};             // in steps of the wheel, positive towards the user and to the right
    Key key = {};                 // for key_down, key_up, and key_repeat, which comes while a key is held
    Button button = Button::left; // for button_down and button_up
    // For key_down and key_repeat: what the key types without Shift and the like, by the user's
    // keyboard layout. While Control is held, 'c' is Ctrl+C. For layouts without Latin letters,
    // it is what a US keyboard has there. 0 if the key types nothing, as Enter and the arrows.
    char32_t shortcut = 0;
    // For text: what was typed, in UTF-8, by the user's keyboard layout, dead keys and Compose
    // key. It comes after the event of the key, and again when that repeats. Enter, Tab and
    // Backspace are only keys, and shortcuts such as Ctrl+C type nothing.
    std::string text = {};
};

class Window {
public:
    virtual ~Window() = default;

    // Each of these waits, then updates events() and frame(). They return false
    // once the user has closed the window.
    virtual bool next_frame() = 0; // until the screen is ready for a frame: for animations
    // Until there is an event or the time is over: for programs that only draw
    // when something changes. The first call returns a resize event at once.
    virtual bool next_event(double seconds = 1e9) = 0;

    virtual const std::vector<Event> &events() const = 0; // since the last call

    // What to show next, in the size of the window. It keeps what was drawn,
    // except that it becomes black when its size changes.
    virtual Image &frame() = 0;
    // Shows the frame. Waits if the last one has not been shown yet, which can
    // be long if the window is hidden.
    virtual void present() = 0;
    // The same for renderers: shows what draw writes instead, in the size of the
    // frame. If bgra is set, blue and red are exchanged compared with images.
    virtual void present(const std::function<void(std::uint32_t *pixels, bool bgra)> &draw) = 0;

    // The text on the clipboard, in UTF-8 and with lines that end in \n. It is empty if there
    // is none, or if the program that it comes from does not answer within a second.
    virtual std::string clipboard() = 0;
    // Puts text there. Do it when the user presses a key or a button, since Wayland does not
    // allow it otherwise. On Linux, others get the text from this window, while it waits for
    // events; once it is closed, only a clipboard manager may still have it.
    virtual void set_clipboard(const std::string &text) = 0;

    // How many pixels there are for each unit of a normal display: 2 on many
    // small displays with a high resolution. Always 1 with X11.
    virtual float scale() const = 0;
};

struct WindowOptions {
    std::string title = "gesso";
    int width = 800, height = 600; // before the scale of the display; some window managers decide themselves
    std::string app_id = "gesso";  // for the rules of window managers
};

// On Linux, uses Wayland if WAYLAND_DISPLAY is set and X11 otherwise, or if that fails.
// Throws std::runtime_error if there is neither; the functions of a window do so
// if the display server reports an error.
std::unique_ptr<Window> open_window(const WindowOptions &options = {});

// The same as best_renderer() in gesso.h, but if there are several GPUs, it takes the one that
// the window is shown with, if possible. Frames then need no copy through main memory.
std::unique_ptr<Renderer> best_renderer(Window &window);

} // namespace gesso

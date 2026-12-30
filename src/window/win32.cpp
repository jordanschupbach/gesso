#ifdef _WIN32
// Windows on Windows, from version 10 on.
//
// Each window has a thread of its own. While somebody drags or resizes a window,
// the system does not return to the thread that the window belongs to, and an
// animation in the same thread would stand still. What happens to the window goes
// to the thread of the program as a list of functions to call there.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#include "gpu/library.h"
#include "window/base.h"
#include "window/keymap.h"
#include <windows.h>
#include <windowsx.h>
#include <imm.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <cwctype>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>

namespace gesso::window {
namespace {

using Clock = std::chrono::steady_clock;

// The system numbers keys like Linux, except for those that came later.
int key_code(WPARAM key, LPARAM info) {
    unsigned code = static_cast<unsigned>(info >> 16) & 0x1ff; // with 0x100 for the later ones
    if ((code & 0xff) == 0) {                                  // from a program that only gives the key's meaning
        code = MapVirtualKeyW(static_cast<UINT>(key), MAPVK_VK_TO_VSC_EX);
        code = (code & 0xff) | ((code >> 8) == 0xe0 ? 0x100u : 0u);
    }
    if (key == VK_PAUSE) return 119;
    if (key == VK_NUMLOCK) return 69;
    if (key == VK_SNAPSHOT) return static_cast<int>(Key::print_screen); // has another number while Alt is down
    if (code < 0x100) return static_cast<int>(code);
    switch (code & 0xff) {
    case 0x1c: return static_cast<int>(Key::keypad_enter);
    case 0x1d: return static_cast<int>(Key::right_control);
    case 0x35: return static_cast<int>(Key::keypad_divide);
    case 0x38: return static_cast<int>(Key::right_alt);
    case 0x47: return static_cast<int>(Key::home);
    case 0x48: return static_cast<int>(Key::up);
    case 0x49: return static_cast<int>(Key::page_up);
    case 0x4b: return static_cast<int>(Key::left);
    case 0x4d: return static_cast<int>(Key::right);
    case 0x4f: return static_cast<int>(Key::end);
    case 0x50: return static_cast<int>(Key::down);
    case 0x51: return static_cast<int>(Key::page_down);
    case 0x52: return static_cast<int>(Key::insert);
    case 0x53: return static_cast<int>(Key::delete_);
    case 0x5b: return static_cast<int>(Key::left_meta);
    case 0x5c: return static_cast<int>(Key::right_meta);
    case 0x5d: return static_cast<int>(Key::menu);
    default: return 0;
    }
}

// For Event::shortcut. Letter keys have the same name in all layouts that are not Latin.
char32_t shortcut(WPARAM key, int code) {
    char32_t c = MapVirtualKeyW(static_cast<UINT>(key), MAPVK_VK_TO_CHAR) & 0xffff;
    if (c >= 'A' && c <= 'Z') return c | 32;
    if (c >= 0x80 && VkKeyScanW(L'a') == -1) return us_character(static_cast<std::size_t>(code));
    return c < 0x20 || c == 0x7f ? 0 : static_cast<char32_t>(std::towlower(static_cast<wint_t>(c)));
}

std::wstring wide(const std::string &text) {
    int size = static_cast<int>(text.size()), n = MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0);
    std::wstring result(static_cast<std::size_t>(n), L' ');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), size, result.data(), n);
    return result;
}

std::string narrow(std::wstring_view text) {
    int size = static_cast<int>(text.size()), n = WideCharToMultiByte(CP_UTF8, 0, text.data(), size, nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(n), ' ');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), size, result.data(), n, nullptr, nullptr);
    return result;
}

// Only one program at a time can use the clipboard, usually for a moment.
class OpenClipboardFor {
public:
    explicit OpenClipboardFor(HWND window) {
        for (int i = 0; i < 100 && !(open_ = OpenClipboard(window)); i++) Sleep(10);
    }
    ~OpenClipboardFor() {
        if (open_) CloseClipboard();
    }
    OpenClipboardFor(const OpenClipboardFor &) = delete;
    OpenClipboardFor &operator=(const OpenClipboardFor &) = delete;
    explicit operator bool() const { return open_; }

private:
    bool open_ = false;
};

class Win32Window : public Base {
public:
    explicit Win32Window(const WindowOptions &options) {
        thread_ = std::thread([this, options] { run(options); });
        std::unique_lock lock(mutex_);
        arrived_.wait(lock, [this] { return window_ || error_; });
        if (window_) return;
        lock.unlock();
        thread_.join();
        throw std::runtime_error("cannot open a window: error " + std::to_string(error_));
    }
    ~Win32Window() override {
        PostMessageW(window_, WM_APP, 0, 0); // only its own thread can destroy it
        thread_.join();
    }

    void set_title(const std::string &title) override { SetWindowTextW(window_, wide(title).c_str()); }
    void set_cursor(Cursor cursor) override {
        if (shape_.exchange(cursor) != cursor) PostMessageW(window_, change_cursor, 0, 0);
    }
    void set_text_input(std::optional<Rect> cursor) override {
        {
            std::lock_guard lock(mutex_);
            text_cursor_ = cursor;
        }
        PostMessageW(window_, change_text_input, 0, 0);
    }
    void set_object(std::function<std::intptr_t(void *, std::uintptr_t, std::intptr_t)> answer) override {
        std::lock_guard lock(mutex_);
        object_ = std::make_shared<const decltype(answer)>(std::move(answer));
    }
    void wake() override {
        post([this] { woken_ = true; });
    }

    static void wait(const std::vector<Base *> &windows, double seconds) {
        std::vector<Win32Window *> painted;
        std::unique_lock bell(bell_mutex);
        const auto before = rings;
        bell.unlock();
        for (Base *w : windows) {
            auto &window = static_cast<Win32Window &>(*w);
            std::lock_guard lock(window.mutex_);
            if (!window.messages_.empty() || window.closed_) seconds = 0;
            if (std::exchange(window.painted_, false)) painted.push_back(&window);
        }
        if (!painted.empty()) { // once for all of them
            painted.front()->wait_for_screen();
            for (Win32Window *w : painted) w->waiting_ = false;
            return;
        }
        bell.lock();
        if (seconds > 0) rang.wait_for(bell, std::chrono::duration<double>(std::min(seconds, 1e6)), [&] { return rings != before; });
    }

protected:
    void receive(double seconds) override {
        std::vector<std::function<void()>> messages;
        {
            std::unique_lock lock(mutex_);
            if (seconds > 0 && messages_.empty() && !painted_)
                arrived_.wait_for(lock, std::chrono::duration<double>(std::min(seconds, 1e6)));
            if (seconds > 0 && painted_) {
                painted_ = false;
                lock.unlock();
                wait_for_screen();
                waiting_ = false;
                lock.lock();
            }
            messages.swap(messages_);
        }
        for (const auto &message : messages) message();
    }

    using Base::show;
    void show(int width, int height, const Draw &draw) override {
        if (surface_visible_) ShowWindow(static_cast<HWND>(surface_->window), SW_HIDE);
        surface_visible_ = false;
        back_.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
        draw(back_.data(), true);
        {
            std::lock_guard lock(mutex_);
            std::swap(front_, back_);
            front_width_ = width, front_height_ = height;
            new_ = true;
        }
        InvalidateRect(window_, nullptr, FALSE); // leads to paint(), once the window is visible
    }

    // The surface is a window within this one that covers all of it. Once Direct3D has shown
    // something in a window, nothing else can, so each renderer gets a new one.
    std::shared_ptr<Surface> surface(std::uint64_t renderer) override {
        if (surface_ && surface_for_ == renderer) return surface_;
        if (surface_) SendMessageW(window_, destroy_surface, 0, reinterpret_cast<LPARAM>(surface_->window));
        surface_.reset();
        surface_visible_ = false;
        LRESULT window = SendMessageW(window_, create_surface, 0, 0); // only its own thread can do that
        if (window) surface_ = std::make_shared<Surface>(Surface{reinterpret_cast<void *>(window)});
        surface_for_ = renderer;
        return surface_;
    }
    void surface_changed() override {
        auto window = static_cast<HWND>(surface_->window);
        {
            std::lock_guard lock(mutex_);
            new_ = true;
        }
        if (!surface_visible_) ShowWindow(window, SW_SHOWNA);
        surface_visible_ = true;
        InvalidateRect(window, nullptr, FALSE); // leads to painted(), once the window is visible
    }

    std::string read_clipboard() override {
        std::string text;
        OpenClipboardFor clipboard(window_);
        HANDLE memory = clipboard ? GetClipboardData(CF_UNICODETEXT) : nullptr;
        if (auto *start = memory ? static_cast<const wchar_t *>(GlobalLock(memory)) : nullptr) {
            std::wstring_view all(start, GlobalSize(memory) / sizeof *start);
            text = narrow(all.substr(0, all.find(L'\0')));
            GlobalUnlock(memory);
        }
        return text;
    }

    void set_clipboard(const std::string &text) override {
        std::wstring lines; // which end in \r\n here
        for (wchar_t c : wide(text)) {
            if (c == '\n' && !lines.ends_with('\r')) lines += '\r';
            lines += c;
        }
        std::size_t size = (lines.size() + 1) * sizeof(wchar_t);
        OpenClipboardFor clipboard(window_);
        HGLOBAL memory = clipboard ? GlobalAlloc(GMEM_MOVEABLE, size) : nullptr;
        if (!memory) return;
        std::memcpy(GlobalLock(memory), lines.c_str(), size);
        GlobalUnlock(memory);
        EmptyClipboard();
        if (!SetClipboardData(CF_UNICODETEXT, memory)) GlobalFree(memory); // otherwise it belongs to the system
    }

private:
    // For everything that waits for several windows.
    static inline std::mutex bell_mutex;
    static inline std::condition_variable rang;
    static inline std::uint64_t rings = 0;
    void ring() {
        arrived_.notify_one();
        {
            std::lock_guard lock(bell_mutex);
            rings++;
        }
        rang.notify_all();
    }

    // Until the screen shows what was painted.
    void wait_for_screen() {
        static const auto flush = reinterpret_cast<HRESULT(WINAPI *)()>(gpu::find_function("dwmapi.dll", "DwmFlush"));
        // Without that, or if it does not wait, 60 frames per second.
        if (flush() < 0 || Clock::now() - last_ < std::chrono::milliseconds(1))
            std::this_thread::sleep_until(last_ + std::chrono::microseconds(16667));
        last_ = Clock::now();
    }

    // Everything from here on runs in the thread of the window.

    // Has the function called in the thread of the program.
    void post(std::function<void()> message) {
        {
            std::lock_guard lock(mutex_);
            messages_.push_back(std::move(message));
        }
        ring();
    }

    void run(const WindowOptions &options) {
        // Only for this thread, since the rest of the program may see that differently.
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        HINSTANCE program = GetModuleHandleW(nullptr);
        WNDCLASSEXW type = {};
        type.cbSize = sizeof type;
        type.lpfnWndProc = procedure;
        type.hInstance = program;
        type.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
        type.lpszClassName = L"gesso";
        RegisterClassExW(&type); // fails if there was a window before, which is fine
        type.lpfnWndProc = surface_procedure;
        type.lpszClassName = L"gesso surface";
        RegisterClassExW(&type);
        constexpr DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
        HWND window = CreateWindowExW(0, L"gesso", wide(options.title).c_str(), style, CW_USEDEFAULT, CW_USEDEFAULT,
                                      CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, program, nullptr);
        if (window) {
            // Only now is it known on which screen it is, and so the scale.
            UINT dpi = GetDpiForWindow(window);
            auto pixels = [&](int size) { return MulDiv(size, static_cast<int>(dpi), 96); };
            RECT r = {0, 0, pixels(options.width), pixels(options.height)};
            AdjustWindowRectExForDpi(&r, style, FALSE, 0, dpi);
            SetWindowPos(window, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this)); // from now on, handle() is called
            scale_changed(dpi);
            RECT client;
            GetClientRect(window, &client);
            size_changed(client.right, client.bottom);
        }
        {
            std::lock_guard lock(mutex_);
            window_ = window;
            if (!window) error_ = std::max<DWORD>(GetLastError(), 1);
        }
        arrived_.notify_one();
        if (!window) return;
        ShowWindow(window, SW_SHOWNORMAL);
        MSG message;
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            TranslateMessage(&message); // makes characters of keys, which come after them
            DispatchMessageW(&message);
        }
    }

    void size_changed(int width, int height) {
        post([=, this] { width_ = std::max(width, 1), height_ = std::max(height, 1), ready_ = true; });
    }
    void scale_changed(UINT dpi) {
        post([=, this] { scale_ = static_cast<float>(dpi) / 96; });
    }

    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
        auto *self = reinterpret_cast<Win32Window *>(GetWindowLongPtrW(window, GWLP_USERDATA));
        return self ? self->handle(window, message, w, l) : DefWindowProcW(window, message, w, l);
    }

    LRESULT handle(HWND window, UINT message, WPARAM w, LPARAM l) {
        switch (message) {
        case WM_APP: DestroyWindow(window); return 0;
        case create_surface: {
            RECT r;
            GetClientRect(window, &r);
            HWND surface = CreateWindowExW(WS_EX_NOPARENTNOTIFY, L"gesso surface", L"", WS_CHILD, 0, 0, r.right, r.bottom, window, nullptr,
                                           GetModuleHandleW(nullptr), nullptr);
            if (surface) SetWindowLongPtrW(surface, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
            return reinterpret_cast<LRESULT>(surface);
        }
        case destroy_surface: DestroyWindow(reinterpret_cast<HWND>(l)); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        case WM_CLOSE: post([this] { user_closes(); }); return 0;
        case WM_GETOBJECT: {
            std::unique_lock lock(mutex_);
            const auto answer = object_;
            lock.unlock();
            const LRESULT object = answer && *answer ? (*answer)(window, w, l) : 0;
            if (object) return object;
            break;
        }
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: paint(window); return 0;
        case WM_SIZE:
            if (w == SIZE_MINIMIZED) return 0;
            size_changed(LOWORD(l), HIWORD(l));
            if (HWND surface = FindWindowExW(window, nullptr, L"gesso surface", nullptr))
                SetWindowPos(surface, nullptr, 0, 0, LOWORD(l), HIWORD(l), SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        case WM_DPICHANGED: {
            const RECT &r = *reinterpret_cast<const RECT *>(l);
            scale_changed(LOWORD(w));
            SetWindowPos(window, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }

        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_SYSKEYDOWN: // with Alt
        case WM_SYSKEYUP:
            key_message(window, message, w, l);
            break; // the system handles Alt+F4 and the like
        case WM_CHAR: typed(static_cast<wchar_t>(w)); return 0;
        case change_text_input: change_input(window); return 0;
        case WM_IME_SETCONTEXT:
            if (types_text_) l &= ~static_cast<LPARAM>(ISC_SHOWUICOMPOSITIONWINDOW); // the program shows it
            break;
        case WM_IME_STARTCOMPOSITION:
            if (!types_text_) break;
            place_suggestions(window);
            return 0;
        case WM_IME_COMPOSITION:
            if (!types_text_) break;
            composed(window, l);
            return 0;
        case WM_IME_ENDCOMPOSITION:
            if (types_text_) post([this] { composition("", -1); });
            break;
        case WM_SYSCHAR:
            if (w != ' ') return 0; // for menus, except the one of the window; it would only beep
            break;
        case WM_SYSCOMMAND:
            if ((w & 0xfff0) == SC_KEYMENU && l != ' ') return 0; // Alt alone would wait for a menu
            break;
        case WM_SETFOCUS: post([this] { focus(true); }); return 0;
        case WM_KILLFOCUS:
            post([this] {
                release_keys();
                focus(false);
            });
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(l) != HTCLIENT) break; // the edges have their own
            show_cursor();
            return TRUE;
        case change_cursor:
            if (over_window(window)) show_cursor();
            return 0;

        case WM_MOUSEMOVE:
            if (!follows_) {
                TRACKMOUSEEVENT track = {sizeof track, TME_LEAVE, window, 0};
                follows_ = TrackMouseEvent(&track);
                // Wine does not do it if there is a surface, but only tells when asked.
                TRACKMOUSEEVENT now = {sizeof now, TME_QUERY, nullptr, 0};
                if (!TrackMouseEvent(&now) || now.hwndTrack != window) SetTimer(window, look_for_pointer, 100, nullptr);
            }
            moved(l);
            return 0;
        case WM_TIMER:
            if (w != look_for_pointer) break;
            if (GetCapture() == window || over_window(window)) return 0;
            [[fallthrough]];
        case WM_MOUSELEAVE:
            KillTimer(window, look_for_pointer);
            follows_ = false;
            post([this] { pointer_left(); });
            return 0;
        case WM_LBUTTONDOWN: return button_message(window, Button::left, true, w, l);
        case WM_LBUTTONUP: return button_message(window, Button::left, false, w, l);
        case WM_MBUTTONDOWN: return button_message(window, Button::middle, true, w, l);
        case WM_MBUTTONUP: return button_message(window, Button::middle, false, w, l);
        case WM_RBUTTONDOWN: return button_message(window, Button::right, true, w, l);
        case WM_RBUTTONUP: return button_message(window, Button::right, false, w, l);
        case WM_XBUTTONDOWN:
        case WM_XBUTTONUP:
            button_message(window, HIWORD(w) == XBUTTON1 ? Button::back : Button::forward, message == WM_XBUTTONDOWN, w, l);
            return TRUE;
        case WM_MOUSEWHEEL: scrolled({0, -steps(w)}); return 0; // positive is away from the user
        case WM_MOUSEHWHEEL: scrolled({steps(w), 0}); return 0;
        }
        return DefWindowProcW(window, message, w, l);
    }

    static constexpr UINT create_surface = WM_APP + 1, destroy_surface = WM_APP + 2, change_cursor = WM_APP + 3, change_text_input = WM_APP + 4; // messages

    static constexpr UINT_PTR look_for_pointer = 1; // a timer

    static LRESULT CALLBACK surface_procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
        auto *self = reinterpret_cast<Win32Window *>(GetWindowLongPtrW(window, GWLP_USERDATA));
        switch (message) {
        case WM_NCHITTEST: return HTTRANSPARENT; // the mouse belongs to the window around it
        case WM_ERASEBKGND: return 1;
        case WM_PAINT:
            ValidateRect(window, nullptr);
            if (self) self->painted();
            return 0;
        }
        return DefWindowProcW(window, message, w, l);
    }

    void paint(HWND window) {
        PAINTSTRUCT area;
        HDC dc = BeginPaint(window, &area);
        {
            std::lock_guard lock(mutex_);
            if (!front_.empty()) {
                BITMAPINFO info = {};
                info.bmiHeader.biSize = sizeof info.bmiHeader;
                info.bmiHeader.biWidth = front_width_;
                info.bmiHeader.biHeight = -front_height_; // the first row is the top one
                info.bmiHeader.biPlanes = 1;
                info.bmiHeader.biBitCount = 32;
                info.bmiHeader.biCompression = BI_RGB;
                SetDIBitsToDevice(dc, 0, 0, static_cast<DWORD>(front_width_), static_cast<DWORD>(front_height_), 0, 0, 0,
                                  static_cast<UINT>(front_height_), front_.data(), &info, DIB_RGB_COLORS);
            }
            ExcludeClipRect(dc, 0, 0, front_width_, front_height_);
        }
        FillRect(dc, &area.rcPaint, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH))); // where the window has grown
        EndPaint(window, &area);
        painted();
    }

    // Tells the program, if that was a new frame.
    void painted() {
        {
            std::lock_guard lock(mutex_);
            if (!std::exchange(new_, false)) return;
            painted_ = true;
        }
        ring();
    }

    void key_message(HWND window, UINT message, WPARAM w, LPARAM l) {
        bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
        if (down && w == VK_PROCESSKEY && types_text_) return; // the input method has used it
        int code = key_code(w, l);
        if (w == VK_SHIFT && !down) {
            // If both were down, only one of the two messages comes.
            for (auto [name, side] : {std::pair(VK_LSHIFT, Key::left_shift), std::pair(VK_RSHIFT, Key::right_shift)})
                if (!(GetKeyState(name) & 0x8000)) post([=, this] { key(static_cast<int>(side), false); });
            return;
        }
        if (w == VK_CONTROL && down && code == static_cast<int>(Key::left_control)) {
            // AltGr sends a left Control that nobody pressed, right before it at the same time.
            MSG next;
            if (PeekMessageW(&next, window, WM_KEYFIRST, WM_KEYLAST, PM_NOREMOVE) &&
                (next.message == WM_KEYDOWN || next.message == WM_SYSKEYDOWN) && next.wParam == VK_MENU &&
                (next.lParam & 0x1000000) && next.time == static_cast<DWORD>(GetMessageTime()))
                return;
        }
        bool repeats = down && (l & 1 << 30);
        if (repeats && (w == VK_SHIFT || w == VK_CONTROL || w == VK_MENU || w == VK_LWIN || w == VK_RWIN || w == VK_CAPITAL || w == VK_NUMLOCK)) return;
        post([=, this, letter = down ? shortcut(w, code) : 0] {
            if (w == VK_SNAPSHOT) key(code, true); // the system only tells when it is released
            key(code, down, letter);
        });
    }

    // The input method. Only programs that have asked for it see any difference.
    struct Method {
        template <class F> static F find(const char *name) { return reinterpret_cast<F>(gpu::find_function("imm32.dll", name)); }
        decltype(&ImmGetContext) context = find<decltype(&ImmGetContext)>("ImmGetContext");
        decltype(&ImmReleaseContext) release = find<decltype(&ImmReleaseContext)>("ImmReleaseContext");
        decltype(&ImmGetCompositionStringW) string = find<decltype(&ImmGetCompositionStringW)>("ImmGetCompositionStringW");
        decltype(&ImmAssociateContextEx) associate = find<decltype(&ImmAssociateContextEx)>("ImmAssociateContextEx");
        decltype(&ImmSetCandidateWindow) candidates = find<decltype(&ImmSetCandidateWindow)>("ImmSetCandidateWindow");
        decltype(&ImmSetCompositionWindow) place = find<decltype(&ImmSetCompositionWindow)>("ImmSetCompositionWindow");
    };
    static const Method &method() {
        static const Method one;
        return one;
    }
    std::optional<Rect> text_cursor() {
        std::lock_guard lock(mutex_);
        return text_cursor_;
    }
    void change_input(HWND window) {
        const bool types = text_cursor().has_value();
        if (types != types_text_ || !text_input_used_) {
            method().associate(window, nullptr, types ? IACE_DEFAULT : 0); // without one, keys are only keys
            if (!types) post([this] { composition("", -1); });
        }
        text_input_used_ = true;
        types_text_ = types;
        if (types) place_suggestions(window);
    }
    void place_suggestions(HWND window) {
        const std::optional<Rect> cursor = text_cursor();
        HIMC context = cursor ? method().context(window) : nullptr;
        if (!context) return;
        const POINT at = {static_cast<LONG>(cursor->corner.x), static_cast<LONG>(cursor->corner.y)};
        const RECT around = {at.x, at.y, at.x + std::max(static_cast<LONG>(cursor->size.x), 1L), at.y + static_cast<LONG>(cursor->size.y)};
        CANDIDATEFORM form = {0, CFS_EXCLUDE, at, around};
        method().candidates(context, &form);
        COMPOSITIONFORM place = {CFS_POINT, at, around}; // some input methods only look at this one
        method().place(context, &place);
        method().release(window, context);
    }
    void composed(HWND window, LPARAM what) {
        HIMC context = method().context(window);
        if (!context) return;
        auto read = [&](DWORD which) {
            std::wstring s(static_cast<std::size_t>(std::max(method().string(context, which, nullptr, 0), 0L)) / sizeof(wchar_t), L' ');
            method().string(context, which, s.data(), static_cast<DWORD>(s.size() * sizeof(wchar_t)));
            return s;
        };
        if (what & GCS_RESULTSTR)
            post([this, s = narrow(read(GCS_RESULTSTR))] { composition("", -1), text(s); });
        if (what & GCS_COMPSTR) {
            const std::wstring all = read(GCS_COMPSTR);
            const auto cursor = static_cast<std::size_t>(std::max(method().string(context, GCS_CURSORPOS, nullptr, 0), 0L)) & 0xffff;
            post([this, s = narrow(all), at = static_cast<int>(narrow(std::wstring_view(all).substr(0, cursor)).size())] { composition(s, at); });
        }
        method().release(window, context);
    }

    // Characters come in UTF-16, those above 0xffff in two parts.
    void typed(wchar_t part) {
        if (part >= 0xd800 && part < 0xdc00) return void(first_part_ = part);
        const wchar_t both[] = {first_part_, part};
        bool second = part >= 0xdc00 && part < 0xe000;
        first_part_ = 0;
        if (part < 0x20 || part == 0x7f || (second && !both[0])) return; // Enter, Ctrl+C and the like
        post([this, s = narrow({second ? both : both + 1, second ? 2u : 1u})] { text(s); });
    }

    void moved(LPARAM l) {
        Vec2 position = {static_cast<float>(GET_X_LPARAM(l)), static_cast<float>(GET_Y_LPARAM(l))};
        post([=, this] { pointer_moved(position); });
    }

    LRESULT button_message(HWND window, Button which, bool down, WPARAM w, LPARAM l) {
        // While a button is down, the movements outside the window belong to it too.
        if (down) SetCapture(window);
        else if (!(w & (MK_LBUTTON | MK_MBUTTON | MK_RBUTTON | MK_XBUTTON1 | MK_XBUTTON2))) ReleaseCapture();
        moved(l);
        post([=, this] { button(which, down); });
        if (!down && !over_window(window)) post([this] { pointer_left(); });
        return 0;
    }

    static bool over_window(HWND window) {
        POINT p;
        RECT r;
        return GetCursorPos(&p) && WindowFromPoint(p) == window && ScreenToClient(window, &p) && GetClientRect(window, &r) && PtInRect(&r, p);
    }
    void show_cursor() {
        // By the order of Cursor.
        static constexpr int names[] = {32512, 32513, 32649, 32515, 32646, 32644, 32645, 32642, 32643, 32514, 32648};
        Cursor shape = shape_;
        SetCursor(shape == Cursor::hidden ? nullptr : LoadCursorW(nullptr, MAKEINTRESOURCEW(names[static_cast<std::size_t>(shape)])));
    }

    static float steps(WPARAM w) { return static_cast<float>(GET_WHEEL_DELTA_WPARAM(w)) / WHEEL_DELTA; }
    void scrolled(Vec2 steps) {
        post([=, this] { scroll(steps); });
    }

    wchar_t first_part_ = 0; // of a character
    bool follows_ = false;   // whether the system will tell when the pointer leaves
    bool types_text_ = false, text_input_used_ = false; // see set_text_input()
    std::atomic<Cursor> shape_ = Cursor::arrow;

    std::thread thread_;
    std::vector<std::uint32_t> back_; // only for the program
    Clock::time_point last_;          // when it could go on
    std::shared_ptr<Surface> surface_;
    std::uint64_t surface_for_ = 0; // the renderer
    bool surface_visible_ = false;

    std::mutex mutex_; // for the rest
    std::condition_variable arrived_;
    std::vector<std::function<void()>> messages_;
    HWND window_ = nullptr;
    DWORD error_ = 0;
    std::optional<Rect> text_cursor_;
    std::shared_ptr<const std::function<std::intptr_t(void *, std::uintptr_t, std::intptr_t)>> object_;
    std::vector<std::uint32_t> front_; // what the window shows
    int front_width_ = 0, front_height_ = 0;
    bool new_ = false;     // whether that was not painted yet
    bool painted_ = false; // whether it was, and the program has to know
};

} // namespace

void wait_for_any(const std::vector<Base *> &windows, double seconds) { Win32Window::wait(windows, seconds); }

std::unique_ptr<Window> open_win32(const WindowOptions &options) { return std::make_unique<Win32Window>(options); }

} // namespace gesso::window
#endif

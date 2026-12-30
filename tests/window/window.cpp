// Shows four colors and prints its events, for tests/window/run.sh. F5 copies a short text,
// F6 a long one, and F7 writes what is on the clipboard into the file that is the argument.
// F8 lets other renderers draw first, and then the CPU; F9 the same, and then again the first one.
// F10 shows every cursor and changes the title, F11 wakes the window from another thread, and F12
// opens a second window and waits for both. F3 begins to type text, with an input method, and F4
// ends that. F2 lets the window ask before it closes, once. With a second argument it types text
// and asks from the start. F1 lets it answer screen readers, on Windows.
#include "gesso_window.h"
#include "gpu/library.h"
#include "window/base.h"
#include <cstdio>
#include <thread>
#ifdef _WIN32
#include <cwchar>
#include <windows.h>
#include <imm.h>
#endif

using namespace gesso;

static void clipboard(Window &window, Key key, const char *file) {
    if (key == Key::f5) window.set_clipboard("Grüße, 1 €\nund 😀");
#ifdef _WIN32
    if (key == Key::f5 && OpenClipboard(nullptr)) {
        HANDLE memory = GetClipboardData(CF_UNICODETEXT);
        if (memory && std::wcsstr(static_cast<const wchar_t *>(GlobalLock(memory)), L"\r\nund")) std::printf("lines end as on Windows\n");
        if (memory) GlobalUnlock(memory);
        CloseClipboard();
    }
#endif
    if (key == Key::f6) {
        std::string text;
        for (int i = 1; i <= 160000; i++) text += "Zeile " + std::to_string(i) + ": ä€\n";
        window.set_clipboard(text);
    }
    if (key == Key::f7) {
        std::string text = window.clipboard();
        if (std::FILE *f = std::fopen(file, "wb")) std::fwrite(text.data(), 1, text.size(), f), std::fclose(f);
        std::printf("pasted\n");
    }
}

// Does what the input method of Windows does, in the thread of the window. For the others, there is
// tests/window/method.cpp.
static void compose() {
#ifdef _WIN32
    static WNDPROC before;
    static constexpr UINT now = WM_APP + 100;
    HWND window = FindWindowW(L"gesso", nullptr);
    if (!before)
        before = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(+[](HWND w, UINT message, WPARAM a, LPARAM b) -> LRESULT {
            if (message != now) return CallWindowProcW(before, w, message, a, b);
            auto imm = [](const char *name) { return gpu::find_function("imm32.dll", name); };
            auto context = reinterpret_cast<HIMC(WINAPI *)(HWND)>(imm("ImmGetContext"))(w);
            wchar_t part[] = L"日ほ", all[] = L"日本";
            auto set = reinterpret_cast<BOOL(WINAPI *)(HIMC, DWORD, void *, DWORD, void *, DWORD)>(imm("ImmSetCompositionStringW"));
            set(context, SCS_SETSTR, part, 4, nullptr, 0);
            set(context, SCS_SETSTR, all, 4, nullptr, 0);
            reinterpret_cast<BOOL(WINAPI *)(HIMC, DWORD, DWORD, DWORD)>(imm("ImmNotifyIME"))(context, NI_COMPOSITIONSTR, CPS_COMPLETE, 0);
            return 0;
        })));
    PostMessageW(window, now, 0, 0);
#endif
}

// How many windows get their frames when the program waits for two together.
static int two_windows(Window &first, Renderer &renderer) {
    auto second = open_window({.title = "second", .width = 100, .height = 80});
    auto other = cpu_renderer();
    Scene scene;
    int frames[2] = {};
    bool sized = false;
    while (frames[1] < 5 || (frames[0] < 5 && frames[1] < 60)) { // the first can be hidden by the other
        wait_for_any({&first, second.get()});
        if (!first.next_event(0) || !second->next_event(0)) return 0;
        for (const Event &e : second->events()) sized |= e.type == Event::Type::resize;
        if (first.ready()) renderer.show(scene, rgb(0), first), frames[0]++;
        if (second->ready()) other->show(scene, rgb(0), *second), frames[1]++;
    }
    return sized ? (frames[0] >= 5) + (frames[1] >= 5) : 0;
}

int main(int argc, char **argv) {
    auto window = open_window({.title = "gesso test", .width = 320, .height = 240});
    auto renderer = best_renderer();
    Scene scene;
    int left = 0; // frames to show until everything is quiet
    auto cpu = cpu_renderer(), other = best_renderer();
    Renderer *last = renderer.get();
    bool wakes = false;
    if (argc > 2) window->set_text_input(Rect{{40, 50}, {1, 20}}), window->set_close_events(true);
    while (left ? window->next_frame() : window->next_event()) {
        bool changed = false;
        if (wakes && window->events().empty()) std::printf("woken\n"), wakes = false;
        for (const Event &e : window->events()) {
            const Vec2 p = e.position;
            switch (e.type) {
            case Event::Type::resize:
                std::printf("resize %d %d\n", window->frame().width, window->frame().height);
                changed = true;
                break;
            case Event::Type::key_down:
                std::printf("key_down %d\n", static_cast<int>(e.key));
                std::printf("shortcut %d\n", static_cast<int>(e.shortcut));
                if (argc > 1) clipboard(*window, e.key, argv[1]);
                if (e.key == Key::f8 || e.key == Key::f9) {
                    last = e.key == Key::f8 ? cpu.get() : renderer.get();
                    left = 30;
                    // so that the screen shows whether the last one has drawn
                    scene.fill(Path().rect({20, 20}, {10, 10}), rgb(e.key == Key::f8 ? 0x123456 : 0x654321));
                }
                if (e.key == Key::f10) {
                    for (int c = static_cast<int>(Cursor::hidden); c >= 0; c--) window->set_cursor(static_cast<Cursor>(c));
                    window->set_title("gesso test later");
                    std::printf("cursors\n");
                }
                if (e.key == Key::f11) {
                    wakes = true;
                    std::thread([&] {
                        std::this_thread::sleep_for(std::chrono::milliseconds(300)); // after the key is released
                        window->wake();
                    }).detach();
                }
                if (e.key == Key::f12) std::printf("windows %d\n", two_windows(*window, *renderer)), changed = true;
                if (e.key == Key::f3) window->set_text_input(Rect{{40, 50}, {1, 20}}), compose();
                if (e.key == Key::f4) window->set_text_input({});
                if (e.key == Key::f2) window->set_close_events(true);
#ifdef _WIN32
                if (e.key == Key::f1) { // for this message, 0 is what the system answers
                    HWND hwnd = FindWindowW(L"gesso", nullptr);
                    std::printf("object %d", static_cast<int>(SendMessageW(hwnd, WM_GETOBJECT, 1, 2)));
                    window->set_object([=](void *w, std::uintptr_t a, std::intptr_t b) { return w == hwnd ? static_cast<std::intptr_t>(a * 10) + b : -1; });
                    std::printf(" %d", static_cast<int>(SendMessageW(hwnd, WM_GETOBJECT, 1, 2)));
                    window->set_object({});
                    std::printf(" %d\n", static_cast<int>(SendMessageW(hwnd, WM_GETOBJECT, 1, 2)));
                }
#endif
                break;
            case Event::Type::key_repeat: std::printf("key_repeat %d\n", static_cast<int>(e.key)); break;
            case Event::Type::text: std::printf("text %s\n", e.text.c_str()); break;
            case Event::Type::composition: std::printf("composition %s %d\n", e.text.c_str(), e.cursor); break;
            case Event::Type::key_up: std::printf("key_up %d\n", static_cast<int>(e.key)); break;
            case Event::Type::pointer_move: std::printf("move %g %g\n", p.x, p.y); break;
            case Event::Type::button_down: std::printf("button_down %d %g %g\n", static_cast<int>(e.button), p.x, p.y); break;
            case Event::Type::button_up: std::printf("button_up %d %g %g\n", static_cast<int>(e.button), p.x, p.y); break;
            case Event::Type::scroll: std::printf("scroll %g %g\n", e.scroll.x, e.scroll.y); break;
            case Event::Type::pointer_leave: std::printf("leave\n"); break;
            case Event::Type::focus_in: std::printf("focus\n"); break;
            case Event::Type::focus_out: std::printf("no focus\n"); break;
            case Event::Type::close: // the next time, it closes
                std::printf("asks to close\n");
                window->set_close_events(false);
                break;
            }
        }
        if (changed) {
            scene = {};
            Vec2 half = {static_cast<float>(window->frame().width) / 2, static_cast<float>(window->frame().height) / 2};
            scene.fill(Path().rect({0, 0}, half), rgb(0xff0000));
            scene.fill(Path().rect({half.x, 0}, half), rgb(0x00ff00));
            scene.fill(Path().rect({0, half.y}, half), rgb(0x0000ff));
            scene.fill(Path().rect(half, half), rgb(0x336699));
            left = 30; // frames must keep coming: this takes half a second on most screens
        }
        if (left) {
            Renderer *now = left > 20 ? renderer.get() : left > 10 ? other.get() : last;
            now->show(scene, rgb(0), *window);
            if (!--left) std::printf("frames %s\nshown\n", dynamic_cast<window::Base &>(*window).shares_frames() ? "shared" : "copied");
        }
        std::fflush(stdout);
    }
    std::printf("closed\n");
}

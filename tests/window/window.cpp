// Shows four colors and prints its events, for tests/window/run.sh. F5 copies a short text,
// F6 a long one, and F7 writes what is on the clipboard into the file that is the argument.
// F8 lets other renderers draw first, and then the CPU; F9 the same, and then again the first one.
#include "gesso_window.h"
#include "window/base.h"
#include <cstdio>
#ifdef _WIN32
#include <cwchar>
#include <windows.h>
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

int main(int argc, char **argv) {
    auto window = open_window({.title = "gesso test", .width = 320, .height = 240});
    auto renderer = best_renderer();
    Scene scene;
    int left = 0; // frames to show until everything is quiet
    auto cpu = cpu_renderer(), other = best_renderer();
    Renderer *last = renderer.get();
    while (left ? window->next_frame() : window->next_event()) {
        bool changed = false;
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
                break;
            case Event::Type::key_repeat: std::printf("key_repeat %d\n", static_cast<int>(e.key)); break;
            case Event::Type::text: std::printf("text %s\n", e.text.c_str()); break;
            case Event::Type::key_up: std::printf("key_up %d\n", static_cast<int>(e.key)); break;
            case Event::Type::pointer_move: std::printf("move %g %g\n", p.x, p.y); break;
            case Event::Type::button_down: std::printf("button_down %d %g %g\n", static_cast<int>(e.button), p.x, p.y); break;
            case Event::Type::button_up: std::printf("button_up %d %g %g\n", static_cast<int>(e.button), p.x, p.y); break;
            case Event::Type::scroll: std::printf("scroll %g %g\n", e.scroll.x, e.scroll.y); break;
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

// Shows a PNG or JPEG file: make run-view ARGS=photo.png. The wheel zooms, the mouse moves the
// picture, 0 shows all of it, 1 shows it in its own size, Escape ends.
#include "gesso_window.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>

using namespace gesso;

int main(int argc, char **argv) try {
    if (argc != 2) {
        std::fprintf(stderr, "usage: view FILE\n");
        return 1;
    }
    const Picture picture = Picture::load(argv[1]);
    auto window = open_window({.title = std::string("gesso: ") + argv[1]});
    auto renderer = best_renderer(*window);
    float zoom = 0; // 0 shows all of it
    Vec2 center = picture.size() * 0.5f, last;
    bool dragging = false;

    while (window->next_event()) {
        const Vec2 size = {static_cast<float>(window->frame().width), static_cast<float>(window->frame().height)}, middle = size * 0.5f;
        const float all = std::min({size.x / picture.size().x, size.y / picture.size().y, 1.0f});
        auto shown = [&] { return zoom > 0 ? zoom : all; };
        for (const Event &e : window->events()) {
            if (e.type == Event::Type::button_down) dragging = true;
            if (e.type == Event::Type::button_up) dragging = false;
            if (e.type == Event::Type::pointer_move) {
                if (dragging) center = center - (e.position - last) * (1 / shown());
                last = e.position;
            }
            if (e.type == Event::Type::scroll) { // what is under the pointer stays there
                float next = std::clamp(shown() * std::pow(1.2f, -e.scroll.y), std::min(all, 0.01f), 100.0f);
                center = center + (e.position - middle) * (1 / shown() - 1 / next);
                zoom = next;
            }
            if (e.type != Event::Type::key_down) continue;
            if (e.key == Key::escape) return 0;
            if (e.key == Key::digit_0) zoom = 0, center = picture.size() * 0.5f;
            if (e.key == Key::digit_1) zoom = 1;
        }
        Vec2 corner = middle - center * shown();
        // Whole pixels keep it sharp in its own size.
        if (shown() == 1) corner = {std::round(corner.x), std::round(corner.y)};
        Scene scene;
        scene.picture(picture, corner, picture.size() * shown());
        renderer->show(scene, rgb(0x30343a), *window);
    }
} catch (const std::runtime_error &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}

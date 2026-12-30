// Drawing with the mouse. The wheel changes the width, 1 to 5 the color,
// Backspace takes back a line, Escape ends. It only draws when something changes.
#include "gesso_window.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace gesso;

struct Line {
    Path path;
    Vec2 last;
    float width;
    Color color;
};

int main() {
    const Color colors[] = {rgb(0x30363d), rgb(0xd1495b), rgb(0x00798c), rgb(0xedae49), rgb(0x66a182)};
    auto window = open_window({.title = "gesso: draw"});
    auto renderer = best_renderer(*window);
    std::printf("%s\n", renderer->name().c_str());
    std::vector<Line> lines;
    Vec2 pointer;
    float width = 8;
    Color color = colors[0];
    bool drawing = false;

    while (window->next_event()) {
        for (const Event &e : window->events()) {
            switch (e.type) {
            case Event::Type::button_down:
                if (e.button != Button::left) break;
                drawing = true;
                lines.push_back({Path().move_to(e.position), e.position, width, color});
                break;
            case Event::Type::button_up:
                if (drawing && e.button == Button::left) lines.back().path.line_to(lines.back().last);
                if (e.button == Button::left) drawing = false;
                break;
            case Event::Type::pointer_move:
                pointer = e.position;
                if (drawing) { // through the middle between two positions, which makes it smooth
                    Line &line = lines.back();
                    line.path.quad_to(line.last, (line.last + pointer) * 0.5f);
                    line.last = pointer;
                }
                break;
            case Event::Type::scroll: width = std::clamp(width * std::pow(0.85f, e.scroll.y), 1.0f, 100.0f); break;
            case Event::Type::key_down:
                if (e.key == Key::escape) return 0;
                if (e.key == Key::backspace && !drawing && !lines.empty()) lines.pop_back();
                if (e.key >= Key::digit_1 && e.key <= Key::digit_5)
                    color = colors[static_cast<int>(e.key) - static_cast<int>(Key::digit_1)];
                break;
            default: break;
            }
        }
        Scene scene;
        for (const Line &line : lines)
            scene.stroke(line.path, {.width = line.width, .join = Join::round, .cap = Cap::round}, line.color);
        if (!drawing) scene.stroke(Path().circle(pointer, width / 2), {.width = 1.5f}, color);
        renderer->show(scene, rgb(0xfaf6ee), *window);
    }
}

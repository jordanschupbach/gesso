// A small text editor: type, with any keyboard layout, and move with the arrow keys, Home
// and End. Shift or the mouse selects, Ctrl+C, X and V use the clipboard, Ctrl+A selects all.
// Backspace and Delete remove, Escape ends.
#include "gesso_window.h"
#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <vector>

using namespace gesso;

// The next and the previous place in a line of text that a cursor can stand at.
static std::size_t after(const std::string &s, std::size_t at) {
    std::vector<std::size_t> stops = cursor_stops(s);
    return *std::min(std::upper_bound(stops.begin(), stops.end(), at), stops.end() - 1);
}
static std::size_t before(const std::string &s, std::size_t at) {
    std::vector<std::size_t> stops = cursor_stops(s);
    auto stop = std::lower_bound(stops.begin(), stops.end(), at);
    return stop == stops.begin() ? 0 : *(stop - 1);
}

int main() try {
    Font font = Font::system();
    auto window = open_window({.title = "gesso: type"});
    auto renderer = best_renderer(*window);
    std::string text = "Type here.\n";
    std::size_t cursor = text.size(), other = cursor; // what is between them is selected
    bool visible = true;                               // the cursor blinks
    bool shift = false, control = false, dragging = false;

    auto selected = [&] { return text.substr(std::min(cursor, other), std::max(cursor, other) - std::min(cursor, other)); };
    auto move = [&](std::size_t to) {
        cursor = to;
        if (!shift) other = to;
    };
    auto replace = [&](const std::string &with) { // the selection
        std::size_t from = std::min(cursor, other);
        text.replace(from, selected().size(), with);
        cursor = other = from + with.size();
    };

    auto line_start = [&](std::size_t at) { return at ? text.rfind('\n', at - 1) + 1 : 0; };
    auto line_end = [&](std::size_t at) { return std::min(text.find('\n', at), text.size()); };
    auto line_at = [&](std::size_t start) { return std::string_view(text).substr(start, line_end(start) - start); };
    auto runs_left = [&](std::size_t start) { return direction_of(line_at(start)) == Direction::right_to_left; };

    while (window->next_event(0.5)) {
        visible = window->events().empty() ? !visible : true;
        const float size = 24 * window->scale(), margin = 20 * window->scale(), line = font.line_height(size);
        // Where a line begins on the screen: at the right margin, if it runs to the left.
        auto left_of = [&](std::size_t start) { return runs_left(start) ? static_cast<float>(window->frame().width) - margin - font.width(line_at(start), size) : margin; };
        auto x_of = [&](std::size_t start, std::size_t at) { return left_of(start) + font.cursor(line_at(start), at - start, size); };
        // The place in the line that starts there which is closest to x.
        auto closest = [&](std::size_t start, float x) { return start + font.byte_at(line_at(start), x - left_of(start), size); };
        for (const Event &e : window->events()) {
            const bool down = e.type != Event::Type::key_up;
            if (e.type == Event::Type::text) replace(e.text);
            if (e.type == Event::Type::button_down || (e.type == Event::Type::pointer_move && dragging)) {
                std::size_t start = 0;
                for (float y = margin + line; y < e.position.y && line_end(start) < text.size(); y += line) start = line_end(start) + 1;
                cursor = closest(start, e.position.x);
                if (!dragging && !shift) other = cursor;
                dragging = true;
            }
            if (e.type == Event::Type::button_up) dragging = false;
            if (e.key == Key::left_shift || e.key == Key::right_shift) shift = down;
            if (e.key == Key::left_control || e.key == Key::right_control) control = down;
            if (e.type != Event::Type::key_down && e.type != Event::Type::key_repeat) continue;
            if (control) {
                if (e.shortcut == 'a') other = 0, cursor = text.size();
                if ((e.shortcut == 'c' || e.shortcut == 'x') && cursor != other) window->set_clipboard(selected());
                if (e.shortcut == 'x') replace("");
                if (e.shortcut == 'v') replace(window->clipboard());
                continue;
            }
            std::size_t start = line_start(cursor), end = line_end(cursor);
            switch (e.key) {
            case Key::escape: return 0;
            case Key::enter:
            case Key::keypad_enter: replace("\n"); break;
            case Key::backspace:
                if (cursor == other) other = before(text, cursor);
                replace("");
                break;
            case Key::delete_:
                if (cursor == other) other = after(text, cursor);
                replace("");
                break;
            case Key::left: move(runs_left(start) ? after(text, cursor) : before(text, cursor)); break;
            case Key::right: move(runs_left(start) ? before(text, cursor) : after(text, cursor)); break;
            case Key::home: move(start); break;
            case Key::end: move(end); break;
            case Key::up:
                if (start > 0) move(closest(line_start(start - 1), x_of(start, cursor)));
                break;
            case Key::down:
                if (end < text.size()) move(closest(end + 1, x_of(start, cursor)));
                break;
            default: break;
            }
        }
        Scene scene;
        float y = margin;
        for (std::size_t start = 0;; start = line_end(start) + 1, y += line) {
            // What is selected of this line, and a narrow bar if its end is too.
            std::size_t from = std::max(start, std::min(cursor, other)), to = std::min(line_end(start), std::max(cursor, other));
            const float left = left_of(start);
            auto mark = [&](float x, float width) { scene.fill(Path().rect({x, y}, {width, line}), rgb(0xc9dcea)); };
            if (from < to) for (Font::Span s : font.selection(line_at(start), from - start, to - start, size)) mark(left + s.left, s.right - s.left);
            if (from <= to && std::max(cursor, other) > line_end(start)) mark(x_of(start, line_end(start)) - (runs_left(start) ? size / 5 : 0), size / 5);
            scene.text(font, line_at(start), {left, y + font.ascent(size)}, size, rgb(0x22303c));
            if (line_end(start) == text.size()) break;
        }
        if (visible) {
            auto lines = static_cast<float>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(cursor), '\n'));
            Vec2 at = {x_of(line_start(cursor), cursor), margin + lines * line};
            scene.fill(Path().rect(at, {2 * window->scale(), font.ascent(size) + font.descent(size)}), rgb(0xd1495b));
        }
        renderer->show(scene, rgb(0xfaf6ee), *window);
    }
} catch (const std::runtime_error &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}

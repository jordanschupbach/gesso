// Text: sizes, placing it with its measures, outlines and gradients.
#include "gesso.h"
#include <cstdio>
#include <stdexcept>

using namespace gesso;

int main(int argc, char **argv) try {
    const Color ink = rgb(0x22303c), faint = rgb(0x22303c, 0.25f);
    Font font = Font::system(); // or Font::system("DejaVu Serif", {.italic = true}), or Font::load("file.ttf")
    Scene scene;

    // Text can also be a path, for which there are more ways to draw.
    Path title = font.text("gesso", {40, 150}, 130);
    scene.fill(title, LinearGradient{{40, 60}, {420, 150}, {{0, rgb(0xd1495b)}, {1, rgb(0xedae49)}}});
    scene.stroke(title, {.width = 2, .join = Join::round}, ink);

    scene.text(font, "AVATAR To Ty. Größe, Ωμέγα, Привет", {40, 210}, 27, ink);
    float y = 250;
    for (float size : {10.0f, 13.0f, 17.0f, 22.0f}) {
        scene.text(font, "The quick brown fox jumps over the lazy dog", {40, y}, size, ink);
        y += font.line_height(size * 1.2f);
    }

    // On a button, centered in both directions.
    const char *label = "Centered";
    Vec2 corner = {560, 60}, size = {220, 80};
    float width = font.width(label, 32), height = font.ascent(32) - font.descent(32);
    scene.fill(Path().rounded_rect(corner, size, 16), rgb(0x00798c));
    scene.text(font, label, {corner.x + (size.x - width) / 2, corner.y + (size.y + height) / 2}, 32, rgb(0xffffff));

    // Several lines, with the lines that they stand on.
    const char *lines = "Lines end\nwhere the text\nsays so.";
    for (int i = 0; i < 3; i++) {
        float line = 220 + static_cast<float>(i) * font.line_height(26);
        scene.stroke(Path().move_to({580, line}).line_to({580 + font.width(lines, 26), line}), {.width = 1}, faint);
    }
    scene.text(font, lines, {580, 220}, 26, ink);

    scene.text(font, "turned", {0, 0}, 40, rgb(0xd1495b), Affine::translate({650, 400}) * Affine::rotate(-0.3f));

    Image image(840, 440, rgb(0xfaf6ee));
    cpu_renderer()->render(scene, image);
    return image.save_png(argc > 1 ? argv[1] : "text.png") ? 0 : 1;
} catch (const std::runtime_error &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}

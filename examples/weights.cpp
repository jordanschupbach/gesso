// A variable font: one file with every weight, and maybe more that can change. Arguments: the
// picture to make, and the file of such a font; without one, the font of the system is used.
#include "gesso.h"
#include <cstdio>
#include <stdexcept>

using namespace gesso;

int main(int argc, char **argv) try {
    const Color ink = rgb(0x22303c), faint = rgb(0x22303c, 0.6f), red = rgb(0xd1495b);
    const Font font = argc > 2 ? Font::load(argv[2]) : Font::system();
    Scene scene;

    // The same text, getting bolder.
    float y = 60;
    for (float weight : {100.0f, 250.0f, 400.0f, 550.0f, 700.0f, 900.0f}) {
        scene.text(font, std::to_string(static_cast<int>(weight)), {40, y}, 16, faint);
        scene.text(font.vary({{"wght", weight}}), "Hamburgefonstiv, Ärger & 2026", {100, y}, 38, ink);
        y += 52;
    }

    // Each letter with a weight of its own.
    const std::string word = "gradually";
    float x = 40;
    for (std::size_t i = 0; i < word.size(); i++) {
        const Font one = font.vary({{"wght", 100 + 100 * static_cast<float>(i)}});
        scene.text(one, word.substr(i, 1), {x, y + 50}, 90, red);
        x += one.width(word.substr(i, 1), 90);
    }

    // What there is to change in this font.
    y += 100;
    for (const FontAxis &a : font.axes()) {
        char text[100];
        std::snprintf(text, sizeof text, "%s: from %g to %g, usually %g", a.name.c_str(), static_cast<double>(a.least), static_cast<double>(a.most), static_cast<double>(a.usual));
        scene.text(font, text, {40, y}, 16, faint);
        y += 24;
    }

    Image image(840, static_cast<int>(y) + 20, rgb(0xfaf6ee));
    cpu_renderer()->render(scene, image);
    return image.save_png(argc > 1 ? argv[1] : "weights.png") ? 0 : 1;
} catch (const std::runtime_error &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}

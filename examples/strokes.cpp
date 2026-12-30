// Joins, caps and widths. The thin white line is the path that is stroked.
#include "gesso.h"
#include <cmath>

using namespace gesso;

int main(int argc, char **argv) {
    const Color ink = rgb(0x30363d), line = rgb(0xffffff);
    Scene scene;

    const Join joins[] = {Join::miter, Join::round, Join::bevel};
    const Cap caps[] = {Cap::butt, Cap::round, Cap::square};
    for (int i = 0; i < 3; i++) {
        Affine at = Affine::translate({60 + 240 * static_cast<float>(i), 60});
        Path zigzag = Path().move_to({0, 120}).line_to({50, 10}).line_to({100, 120}).line_to({170, 40});
        scene.stroke(zigzag, {.width = 28, .join = joins[i], .cap = caps[i]}, ink, at);
        scene.stroke(zigzag, {.width = 1.5f}, line, at);
    }

    // Closed contours have joins everywhere and no caps.
    for (int i = 0; i < 3; i++) {
        Affine at = Affine::translate({145 + 240 * static_cast<float>(i), 320});
        Path shape;
        for (int k = 0; k < 5; k++) {
            float angle = static_cast<float>(k) * 2.5132741f - 1.5707963f; // two fifths of a turn
            shape.line_to({70 * std::cos(angle), 70 * std::sin(angle)});
        }
        shape.close();
        scene.stroke(shape, {.width = 10, .join = joins[i]}, rgb(0x00798c), at);
    }

    // From a twentieth of a pixel to 6 pixels: thin lines get paler, not broken.
    for (int i = 0; i < 40; i++) {
        float t = static_cast<float>(i) / 39, x = 60 + 680 * t;
        scene.stroke(Path().move_to({x, 440}).quad_to({x + 40, 490}, {x - 10, 550}),
                     {.width = 0.05f + 5.95f * t * t, .cap = Cap::round}, rgb(0xd1495b));
    }

    Image image(800, 600, rgb(0xfaf6ee));
    cpu_renderer()->render(scene, image);
    return image.save_png(argc > 1 ? argv[1] : "strokes.png") ? 0 : 1;
}

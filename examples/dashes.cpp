// Dashed and dotted lines.
#include "gesso.h"
#include <vector>

using namespace gesso;

int main(int argc, char **argv) {
    const Color ink = rgb(0x30363d), blue = rgb(0x00798c), red = rgb(0xd1495b);
    Scene scene;

    // Dashes, dots, both, and round caps, which make each dash as much longer as the line is wide.
    const Stroke strokes[] = {
        {.width = 6, .dashes = {24, 12}},
        {.width = 6, .cap = Cap::round, .dashes = {0, 14}},
        {.width = 6, .dashes = {30, 10, 6, 10}},
        {.width = 6, .cap = Cap::round, .dashes = {20, 16}},
        {.width = 1, .dashes = {4, 3}},
    };
    float y = 50;
    for (const Stroke &stroke : strokes) {
        scene.stroke(Path().move_to({50, y}).line_to({750, y}), stroke, ink);
        y += 32;
    }

    // Around corners and curves.
    scene.stroke(Path().rounded_rect({50, 240}, {200, 140}, 30), {.width = 4, .dashes = {16, 10}}, blue);
    scene.stroke(Path().rect({300, 230}, {200, 160}), {.width = 10, .dashes = {40, 20}, .dash_offset = 20}, blue); // dashes on the corners
    scene.stroke(Path().circle({650, 310}, 70), {.width = 14, .dashes = {10, 11.99f}}, blue);

    // With another offset in each frame they would move.
    for (int i = 0; i < 6; i++) {
        const float k = static_cast<float>(i);
        scene.stroke(Path().move_to({50, 440 + k * 22}).cubic_to({280, 380 + k * 22}, {500, 560 + k * 22}, {750, 430 + k * 22}),
                     {.width = 5, .cap = Cap::round, .dashes = {30, 18}, .dash_offset = k * 8}, red);
    }

    Image image(800, 600, rgb(0xfaf6ee));
    cpu_renderer()->render(scene, image);
    return image.save_png(argc > 1 ? argv[1] : "dashes.png") ? 0 : 1;
}

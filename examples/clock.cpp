// Transforms: every part is drawn around (0, 0), pointing up, and then put in
// its place. The time can be given: clock out.png 10 9 36
#include "gesso.h"
#include <cstdlib>

using namespace gesso;

int main(int argc, char **argv) {
    auto argument = [&](int i, float otherwise) {
        return argc > i ? static_cast<float>(std::atof(argv[i])) : otherwise;
    };
    float second = argument(4, 36), minute = argument(3, 9) + second / 60, hour = argument(2, 10) + minute / 60;

    const Color ink = rgb(0x1d2733), red = rgb(0xd1495b);
    const Affine middle = Affine::translate({300, 300});
    auto turned = [&](float part) { return middle * Affine::rotate(part * 6.2831853f); };

    Scene scene;
    scene.fill(Path().circle({0, 0}, 275), RadialGradient{{0, 0}, 275, {{0.88f, rgb(0, 0.35f)}, {1, rgb(0, 0)}}},
               Affine::translate({300, 312}));
    scene.fill(Path().circle({0, 0}, 250),
               LinearGradient{{0, -250}, {0, 250}, {{0, rgb(0xffffff)}, {1, rgb(0xdfe5ea)}}}, middle);
    scene.stroke(Path().circle({0, 0}, 245), {.width = 10}, ink, middle);

    for (int i = 0; i < 60; i++) {
        bool is_hour = i % 5 == 0;
        Path mark = Path().move_to({0, -224}).line_to({0, is_hour ? -196.0f : -214.0f});
        scene.stroke(mark, {.width = is_hour ? 8.0f : 2.5f}, ink, turned(static_cast<float>(i) / 60));
    }

    scene.stroke(Path().move_to({0, 24}).line_to({0, -125}), {.width = 14, .cap = Cap::round}, ink, turned(hour / 12));
    scene.stroke(Path().move_to({0, 30}).line_to({0, -188}), {.width = 9, .cap = Cap::round}, ink, turned(minute / 60));
    scene.stroke(Path().move_to({0, 45}).line_to({0, -205}), {.width = 3}, red, turned(second / 60));
    scene.fill(Path().circle({0, 0}, 11), red, middle);

    Image image(600, 600, rgb(0xb8c9d3));
    cpu_renderer()->render(scene, image);
    return image.save_png(argc > 1 ? argv[1] : "clock.png") ? 0 : 1;
}

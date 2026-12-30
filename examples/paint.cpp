// Gradients, transparency and the two fill rules.
#include "gesso.h"
#include <cmath>

using namespace gesso;

static Path star(Vec2 center, float radius) {
    Path path;
    for (int k = 0; k < 5; k++) {
        float angle = static_cast<float>(k) * 2.5132741f - 1.5707963f; // two fifths of a turn
        path.line_to(center + Vec2{std::cos(angle), std::sin(angle)} * radius);
    }
    return path.close();
}

int main(int argc, char **argv) {
    Scene scene;

    scene.fill(Path().rounded_rect({40, 40}, {340, 220}, 20),
               LinearGradient{{40, 40}, {380, 260}, {{0, rgb(0x2e1f5e)}, {0.55f, rgb(0xd1495b)}, {1, rgb(0xffc857)}}});

    // A ball: the light is off center, and the shadow fades to nothing.
    scene.fill(Path().circle({0, 0}, 100), RadialGradient{{0, 0}, 100, {{0, rgb(0, 0.45f)}, {1, rgb(0, 0)}}},
               Affine::translate({600, 245}) * Affine::scale(1.1f, 0.2f));
    scene.fill(Path().circle({590, 145}, 95),
               RadialGradient{{555, 105}, 150, {{0, rgb(0xe8fbff)}, {0.35f, rgb(0x30a5bf)}, {1, rgb(0x003d4d)}}});

    const Vec2 center = {210, 430};
    const Color colors[] = {rgb(0xff0000, 0.5f), rgb(0x00c000, 0.5f), rgb(0x0000ff, 0.5f)};
    for (int i = 0; i < 3; i++) {
        float angle = static_cast<float>(i) * 2.0943951f - 1.5707963f;
        scene.fill(Path().circle(center + Vec2{std::cos(angle), std::sin(angle)} * 48, 76), colors[i]);
    }

    scene.fill(star({480, 445}, 95), rgb(0xedae49), {}, FillRule::nonzero);
    scene.fill(star({680, 445}, 95), rgb(0xedae49), {}, FillRule::evenodd);

    Image image(800, 600, rgb(0xfaf6ee));
    cpu_renderer()->render(scene, image);
    return image.save_png(argc > 1 ? argv[1] : "paint.png") ? 0 : 1;
}

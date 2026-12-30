// Pictures: enlarged, smaller, turned, in other shapes. With the name of a PNG file after that
// of the output, it shows that one.
#include "gesso.h"
#include <cmath>
#include <cstdio>
#include <stdexcept>

using namespace gesso;

// A landscape, so that no file is needed.
static Picture landscape() {
    Scene scene;
    const Vec2 size = {480, 320};
    scene.fill(Path().rect({0, 0}, size), LinearGradient{{0, 0}, {0, 220}, {{0, rgb(0x2b4c7e)}, {0.7f, rgb(0xf2a65a)}, {1, rgb(0xffe3b3)}}});
    scene.fill(Path().circle({330, 170}, 34), rgb(0xfff4d6));
    const Color hills[] = {rgb(0x7d5a7a), rgb(0x513b56), rgb(0x2a1f33)};
    for (int i = 0; i < 3; i++) {
        float k = static_cast<float>(i);
        Path hill;
        hill.line_to({0, 320});
        for (float x = 0; x <= 480; x += 4) hill.line_to({x, 190 + k * 35 + 26 * std::sin(x / (60 - k * 9) + k * 2) + 9 * std::sin(x / 17 + k)});
        scene.fill(hill.line_to({480, 320}), hills[i]);
    }
    Image image(480, 320);
    cpu_renderer()->render(scene, image);
    return Picture(std::move(image));
}

int main(int argc, char **argv) try {
    const Picture picture = argc > 2 ? Picture::load(argv[2]) : landscape();
    const float ratio = picture.size().y / picture.size().x;
    Scene scene;

    scene.picture(picture, {40, 40}, {400, 400 * ratio});
    float x = 40, small = 180;
    for (float alpha : {1.0f, 0.8f, 0.6f, 0.4f}) {
        scene.picture(picture, {x, 380}, {small, small * ratio}, alpha);
        x += small + 12, small *= 0.55f;
    }

    const Affine turn = Affine::translate({610, 170}) * Affine::rotate(0.15f);
    scene.fill(Path().rect({-128, -128 * ratio - 8}, {256, 256 * ratio + 16}), rgb(0xffffff), turn);
    scene.picture(picture, {-120, -120 * ratio}, {240, 240 * ratio}, 1, turn);

    // Any shape can show a part of it.
    const float height = 220, width = height / ratio;
    Path circle = Path().circle({560, 450}, 90);
    scene.fill(circle, PicturePaint{picture, {560 - width * 0.68f, 340}, {width, height}});
    scene.stroke(circle, {.width = 6}, rgb(0xffffff));

    Image image(800, 600, rgb(0xe4ded2));
    cpu_renderer()->render(scene, image);
    return image.save_png(argc > 1 ? argv[1] : "pictures.png") ? 0 : 1;
} catch (const std::runtime_error &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}

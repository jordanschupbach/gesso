// Groups: things that fade as one, and things that are only shown inside a shape.
#include "gesso.h"
#include <cmath>
#include <numbers>
#include <string>

using namespace gesso;

static void people(Scene &scene, Vec2 at, float opacity) {
    const Color colors[] = {rgb(0xd1495b, opacity), rgb(0xedae49, opacity), rgb(0x00798c, opacity)};
    for (int i = 0; i < 3; i++) {
        const float k = static_cast<float>(i);
        scene.fill(Path().circle(at + Vec2{k * 60, 0}, 55), colors[i]);
    }
}

int main(int argc, char **argv) {
    const Font font = Font::system();
    const Color ink = rgb(0x30343f);
    Scene scene;

    // On the left each circle is translucent, on the right all of them together are.
    people(scene, {95, 95}, 0.5f);
    scene.text(font, "one by one", {105, 180}, 18, ink);
    scene.begin_group(0.5f);
    people(scene, {405, 95}, 1);
    scene.end_group();
    scene.text(font, "as a group", {417, 180}, 18, ink);

    // A list that scrolls below the round corners of its panel, and fades out at the end.
    const Path panel = Path().rounded_rect({40, 220}, {300, 340}, 28);
    scene.begin_group(panel);
    scene.fill(panel, rgb(0xffffff));
    for (int i = 0; i < 9; i++) {
        const float y = 196 + static_cast<float>(i) * 46;
        scene.begin_group(1 - static_cast<float>(i) * 0.11f);
        if (i % 2) scene.fill(Path().rect({40, y}, {300, 46}), rgb(0xe8eef2));
        scene.fill(Path().circle({72, y + 23}, 14), rgb(0x00798c));
        scene.text(font, "Line " + std::to_string(i + 1), {100, y + 30}, 20, ink);
        scene.end_group();
    }
    scene.end_group();
    scene.stroke(panel, {.width = 2}, rgb(0xb8c4cc));

    // Stripes in a star that has a hole.
    Path star;
    for (int i = 0; i < 10; i++) {
        const float angle = static_cast<float>(i) * std::numbers::pi_v<float> / 5, radius = i % 2 ? 55.0f : 120.0f;
        star.line_to({radius * std::sin(angle), -radius * std::cos(angle)});
    }
    star.close().circle({0, 0}, 28);
    scene.begin_group(star, 1, Affine::translate({570, 340}) * Affine::rotate(0.2f), FillRule::evenodd);
    for (int i = 0; i < 16; i++)
        scene.fill(Path().rect({440, 210 + static_cast<float>(i) * 17}, {260, 9}), i % 2 ? rgb(0xd1495b) : rgb(0xedae49));
    scene.end_group();

    // Text can be the shape as well.
    scene.text(font, "Groups", {385, 550}, 104, ink);
    scene.draws.back().kind = Scene::Draw::Kind::clipped_group;
    people(scene, {430, 520}, 1);
    people(scene, {610, 500}, 1);
    scene.end_group();

    Image image(800, 600, rgb(0xf6f1e7));
    cpu_renderer()->render(scene, image);
    return image.save_png(argc > 1 ? argv[1] : "groups.png") ? 0 : 1;
}

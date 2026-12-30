// Frosted glass: panels that blur what is behind them.
#include "gesso.h"
#include <cmath>

using namespace gesso;

// Blurs what is there, and adds a tint, a border that catches the light, and a shadow around it.
static void glass(Scene &scene, const Rect &r, float radius, float blur, Color tint) {
    const Path shape = Path().rounded_rect(r.corner, r.size, radius);
    // The shadow would darken the glass itself, so it is only shown outside.
    const Path outside = Path().rect({-100, -100}, {1000, 800}).rounded_rect(r.corner, r.size, radius);
    scene.begin_group(outside, 1, {}, FillRule::evenodd);
    scene.begin_shadow({{0, 10}, 14, rgb(0x101030, 0.45f)});
    scene.fill(shape, rgb(0x101030));
    scene.end_group();
    scene.end_group();

    scene.blur_behind(shape, blur);
    scene.fill(shape, tint);
    const Vec2 end = r.corner + r.size;
    scene.stroke(Path().rounded_rect(r.corner + Vec2{0.5f, 0.5f}, r.size - Vec2{1, 1}, radius), {.width = 1},
                 LinearGradient{r.corner, end, {{0, rgb(0xffffff, 0.8f)}, {0.5f, rgb(0xffffff, 0.15f)}, {1, rgb(0xffffff, 0.5f)}}});
}

int main(int argc, char **argv) {
    const Font font = Font::system(), bold = Font::system("", {.bold = true});
    const Color white = rgb(0xffffff), pale = rgb(0xffffff, 0.75f);
    Scene scene;

    // Something to look at
    scene.fill(Path().rect({0, 0}, {800, 600}), LinearGradient{{0, 0}, {800, 600}, {{0, rgb(0x2b1055)}, {0.5f, rgb(0xb0417e)}, {1, rgb(0xffb35c)}}});
    scene.fill(Path().circle({600, 150}, 90), rgb(0xffe08a));
    scene.fill(Path().circle({170, 440}, 130), rgb(0x3ec1d3));
    for (int i = 0; i < 9; i++) {
        const float x = static_cast<float>(i) * 100;
        scene.stroke(Path().move_to({x - 150, 620}).cubic_to({x, 350}, {x - 100, 250}, {x + 150, -20}), {.width = 6}, rgb(0xffffff, 0.35f));
    }
    scene.text(bold, "Frosted glass", {60, 330}, 100, white);

    glass(scene, {{70, 60}, {300, 210}}, 24, 12, rgb(0xffffff, 0.15f));
    scene.text(bold, "Light", {95, 110}, 28, white);
    scene.text(font, "a blur of 12", {95, 140}, 17, pale);

    glass(scene, {{430, 60}, {300, 210}}, 24, 12, rgb(0x101020, 0.45f));
    scene.text(bold, "Dark", {455, 110}, 28, white);
    scene.text(font, "the same blur", {455, 140}, 17, pale);

    // Over the letters, from almost clear to no letters at all
    for (int i = 0; i < 4; i++) {
        const float x = 70 + static_cast<float>(i) * 170, blur = std::exp2(static_cast<float>(i + 1));
        glass(scene, {{x, 290}, {150, 110}}, 18, blur, rgb(0xffffff, 0.12f));
        scene.text(bold, std::to_string(static_cast<int>(blur)), {x + 12, 390}, 18, white);
    }

    // As wide as the window
    glass(scene, {{-20, 520}, {840, 100}}, 0, 20, rgb(0xffffff, 0.25f));
    scene.text(font, "Nothing fades at the edges of the image.", {40, 568}, 20, white);

    Image image(800, 600);
    cpu_renderer()->render(scene, image);
    return image.save_png(argc > 1 ? argv[1] : "glass.png") ? 0 : 1;
}

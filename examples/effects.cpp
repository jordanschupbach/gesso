// Shadows, blurs and glowing text.
#include "gesso.h"
#include <string>

using namespace gesso;

int main(int argc, char **argv) {
    const Font font = Font::system(), bold = Font::system("", {.bold = true});
    const Color ink = rgb(0x30343f), paper = rgb(0xffffff);
    Scene scene;

    // The further away, the larger and paler.
    for (int i = 0; i < 4; i++) {
        const float height = static_cast<float>(1 << i) * 1.5f, x = 40 + static_cast<float>(i) * 185;
        scene.begin_shadow({{0, height}, height, rgb(0x203040, 0.45f - 0.05f * static_cast<float>(i))});
        scene.fill(Path().rounded_rect({x, 40}, {155, 110}, 12), paper);
        scene.end_group();
        scene.text(font, "blur " + std::to_string(height).substr(0, height < 10 ? 3 : 2), {x + 20, 102}, 20, ink);
    }

    // All that is in the group has one shadow.
    scene.begin_shadow({{6, 8}, 5, rgb(0x203040, 0.5f)});
    scene.fill(Path().circle({110, 260}, 60), rgb(0xd1495b));
    scene.fill(Path().rounded_rect({130, 225}, {150, 70}, 35), rgb(0xedae49));
    scene.stroke(Path().move_to({60, 350}).cubic_to({140, 290}, {200, 400}, {290, 330}), {.width = 12, .cap = Cap::round}, rgb(0x00798c));
    scene.end_group();

    // From sharp to blurred.
    for (int i = 0; i < 4; i++) {
        const float x = 350 + static_cast<float>(i) * 105, blur = i ? static_cast<float>(1 << i) : 0;
        scene.begin_blur(blur);
        scene.fill(Path().rect({x, 220}, {80, 80}), LinearGradient{{x, 220}, {x + 80, 300}, {{0, rgb(0x00798c)}, {1, rgb(0xedae49)}}});
        scene.text(bold, "Aa", {x + 14, 276}, 40, paper);
        scene.end_group();
        scene.text(font, i ? std::to_string(1 << i) : "0", {x + 34, 352}, 18, ink);
    }

    // Light is a shadow in a light color.
    const Path night = Path().rounded_rect({40, 400}, {720, 160}, 24);
    scene.begin_group(night);
    scene.fill(night, rgb(0x14182b));
    scene.begin_shadow({{}, 24, rgb(0xff3d81)});
    scene.begin_shadow({{}, 6, rgb(0xff8ab4)});
    scene.text(bold, "gesso", {235, 515}, 110, rgb(0xfff0f6));
    scene.end_group();
    scene.end_group();
    scene.end_group();

    Image image(800, 600, rgb(0xe9edf0));
    cpu_renderer()->render(scene, image);
    return image.save_png(argc > 1 ? argv[1] : "effects.png") ? 0 : 1;
}

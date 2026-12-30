// Text in Arabic, Hebrew, Hindi, Thai and others, ligatures, what a text field needs, and emoji.
// Letters that the font does not have come from others.
#include "gesso.h"
#include <cstdio>
#include <stdexcept>

using namespace gesso;

int main(int argc, char **argv) try {
    const Color ink = rgb(0x22303c), faint = rgb(0x22303c, 0.6f), red = rgb(0xd1495b);
    Font font = Font::system();
    Scene scene;
    const float left = 40, right = 800;

    // Letters join, and take other shapes for it. Marks find their place on them.
    scene.text(font, "السلام عليكم", {left, 90}, 56, red);
    scene.text(font, "بِسْمِ اللَّهِ", {460, 90}, 56, rgb(0x00798c));

    // Text that runs to the left is laid out from its right side. Names and numbers in it do not.
    const char *paragraph = "نص عربي طويل يُكسر إلى سطور، وفيه أسماء مثل gesso وأرقام مثل 2026 (بين قوسين).";
    float y = 160;
    for (std::string_view line : font.lines(paragraph, 26, 420)) {
        scene.text(font, line, {right - font.width(line, 26), y}, 26, ink);
        y += font.line_height(26);
    }
    scene.text(font, "English with עברית in it", {left, 160}, 22, ink);
    scene.text(font, "office, waffle, fjord", {left, 200}, 22, ink);

    // What is selected can be in several places, and the cursor in the middle of a ligature.
    const std::string field = "field ملف fi";
    const std::size_t from = 2, to = 10;
    const Vec2 at = {left, 300};
    const float size = 40;
    for (Font::Span s : font.selection(field, from, to, size))
        scene.fill(Path().rect({at.x + s.left, at.y - font.ascent(size)}, {s.right - s.left, font.line_height(size)}), rgb(0xc9dcea));
    scene.text(font, field, at, size, ink);
    scene.fill(Path().rect({at.x + font.cursor(field, to, size), at.y - font.ascent(size)}, {2, font.line_height(size)}), red);

    scene.text(font, "नमस्ते, हिन्दी: क्षत्रिय, कर्म, विद्यार्थी", {left, 390}, 40, ink);
    scene.text(font, "from right to left: 1, 2, 3", {left, 430}, 16, faint, {}, Direction::right_to_left);

    // Thai, Khmer, Burmese, Sinhala and Tibetan: signs go above, below and before their letters.
    scene.text(font, "น้ำใจ ผู้ใหญ่  ភាសាខ្មែរ ស្ត្រី  မြန်မာ အင်္ဂလိပ်", {left, 495}, 34, ink);
    scene.text(font, "ශ්‍රී ලංකාව  བཀྲ་ཤིས་བདེ་ལེགས།", {left, 555}, 34, ink);

    // Emoji are in color, but some of them only if a character after them says so, or not at all.
    scene.text(font, "😀🚀🌍🎸 👍👍🏽👍🏿 👩‍💻🏳️‍🌈🇧🇷", {left, 635}, 44, ink);
    scene.text(font, "❤ ❤️ ☎ ☎️ 1 1️⃣ 😀︎", {left, 690}, 32, ink);
    scene.text(font, "half 🌈🍕", {460, 690}, 32, rgb(0x22303c, 0.5f));

    Image image(840, 725, rgb(0xfaf6ee));
    cpu_renderer()->render(scene, image);
    return image.save_png(argc > 1 ? argv[1] : "scripts.png") ? 0 : 1;
} catch (const std::runtime_error &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}

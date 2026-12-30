// The CPU backend on a 1920x1080 frame. Items are pixels that are covered, or
// shapes where there are many small ones.
#include "../tests/memory_window.h"
#include "bench.h"
#include "gesso.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>

using namespace gesso;

// GESSO_RENDERER=vulkan or opengl measures a GPU instead, showing frames in a window that
// only exists in memory.
static void draw(bench::Bench &b, const Scene &scene, double items) {
    static const bool gpu = std::getenv("GESSO_RENDERER");
    static const std::unique_ptr<Renderer> renderer = gpu ? best_renderer() : cpu_renderer();
    static const int once = std::printf("# %s\n", renderer->name().c_str());
    (void)once;
    MemoryWindow window(1920, 1080, false);
    b.items(items);
    while (b.next()) {
        if (gpu) renderer->show(scene, rgb(0xffffff), window);
        else renderer->render(scene, window.image);
        bench::keep(&window);
    }
}

static const Path frame = Path().rect({0, 0}, {1920, 1080});
static constexpr double pixels = 1920 * 1080;

BENCH(rect_opaque) {
    Scene scene;
    scene.fill(frame, rgb(0x336699));
    draw(b, scene, pixels);
}

BENCH(rect_translucent) {
    Scene scene;
    scene.fill(frame, rgb(0x336699, 0.5f));
    draw(b, scene, pixels);
}

BENCH(rect_linear_gradient) {
    Scene scene;
    scene.fill(frame, LinearGradient{{0, 0}, {1920, 1080}, {{0, rgb(0x336699)}, {1, rgb(0xffcc00)}}});
    draw(b, scene, pixels);
}

BENCH(rect_radial_gradient) {
    Scene scene;
    scene.fill(frame, RadialGradient{{960, 540}, 1000, {{0, rgb(0x336699)}, {1, rgb(0xffcc00)}}});
    draw(b, scene, pixels);
}

BENCH(circle_large) {
    Scene scene;
    scene.fill(Path().circle({960, 540}, 500), rgb(0x336699));
    draw(b, scene, 3.14159 * 500 * 500);
}

static Vec2 anywhere(std::mt19937 &random) {
    return {static_cast<float>(random() % 1920), static_cast<float>(random() % 1080)};
}

BENCH(circles_small_1000) {
    std::mt19937 random(1);
    Scene scene;
    for (int i = 0; i < 1000; i++) scene.fill(Path().circle(anywhere(random), 8), rgb(random() & 0xffffff));
    draw(b, scene, 1000);
}

BENCH(strokes_1000) {
    std::mt19937 random(1);
    Scene scene;
    for (int i = 0; i < 1000; i++) {
        Vec2 p = anywhere(random);
        Path path = Path().move_to(p).cubic_to(p + Vec2{40, 0}, p + Vec2{0, 40}, p + Vec2{40, 40});
        scene.stroke(path, {.width = 2, .join = Join::round, .cap = Cap::round}, rgb(random() & 0xffffff));
    }
    draw(b, scene, 1000);
}

BENCH(polygon_10000_edges) {
    Path star;
    for (int i = 0; i < 10000; i++) {
        float angle = static_cast<float>(i) * 0.00062831853f, r = i % 2 ? 530.0f : 400.0f;
        star.line_to({960 + r * std::cos(angle), 540 + r * std::sin(angle)});
    }
    Scene scene;
    scene.fill(star, rgb(0x336699));
    draw(b, scene, 10000);
}

// A picture on the whole frame. Items are pixels of the frame.
static Picture noise(int width, int height, bool opaque) {
    std::mt19937 random(1);
    Image image(width, height);
    for (std::uint32_t &p : image.pixels) p = to_pixel(rgb(random() & 0xffffff, opaque ? 1 : 0.5f));
    return Picture(std::move(image));
}
static void draw_picture(bench::Bench &b, const Picture &picture, Vec2 size, const Affine &transform = {}) {
    Scene scene;
    scene.picture(picture, {0, 0}, size, 1, transform);
    draw(b, scene, pixels);
}

BENCH(picture_exact) { draw_picture(b, noise(1920, 1080, true), {1920, 1080}); }
BENCH(picture_translucent) { draw_picture(b, noise(1920, 1080, false), {1920, 1080}); }
BENCH(picture_enlarged) { draw_picture(b, noise(800, 600, true), {1920, 1080}); }
BENCH(picture_smaller_4k) { draw_picture(b, noise(3840, 2160, true), {1920, 1080}); }
BENCH(picture_turned) { draw_picture(b, noise(1920, 1080, true), {2300, 1300}, Affine::translate({100, -100}) * Affine::rotate(0.1f)); }

BENCH(picture_1000_sprites) { // items are the sprites
    Picture sprite = noise(32, 32, false);
    Scene scene;
    for (int i = 0; i < 1000; i++) scene.picture(sprite, {static_cast<float>(i % 50) * 38.4f, static_cast<float>(i / 50) * 54}, sprite.size());
    draw(b, scene, 1000);
}

BENCH(png_read) { // items are pixels
    const std::vector<std::uint8_t> file = noise(1920, 1080, true).image().encode_png();
    b.items(pixels);
    while (b.next()) {
        Image image = Image::decode(file);
        bench::keep(&image);
    }
}

BENCH(picture_levels) { // what drawing a new picture smaller costs once
    const Image image = noise(1920, 1080, true).image();
    b.items(pixels);
    while (b.next()) {
        Picture picture(image);
        bench::keep(&picture.level(1));
    }
}

// A page of small text. Items are characters.
static const std::string page = [] {
    std::string s;
    for (int i = 0; i < 60; i++) s += "The quick brown fox jumps over the lazy dog, and then it does so again. 0123456789\n";
    return s;
}();

static const Font &page_font() {
    static const Font font = Font::system();
    return font;
}

BENCH(text_outlines) {
    const Font &font = page_font();
    b.items(static_cast<double>(page.size()));
    while (b.next()) {
        Path path = font.text(page, {10, 20}, 14);
        bench::keep(&path);
    }
}

BENCH(text_layout) {
    const Font &font = page_font();
    b.items(static_cast<double>(page.size()));
    while (b.next()) {
        Scene scene;
        scene.text(font, page, {10, 20}, 14, rgb(0x222222));
        bench::keep(&scene);
    }
}

// The same amount of work in Arabic, whose letters depend on those around them.
BENCH(text_layout_arabic) {
    const Font &font = page_font();
    std::string text;
    for (int i = 0; i < 60; i++) text += "نص عربي طويل يُكسر إلى سطور، وفيه أسماء مثل gesso وأرقام مثل 2026 (بين قوسين).\n";
    b.items(static_cast<double>(font.glyphs(text, {0, 0}, 14).size()));
    while (b.next()) {
        Scene scene;
        scene.text(font, text, {10, 20}, 14, rgb(0x222222));
        bench::keep(&scene);
    }
}

// Breaking one long paragraph into lines.
BENCH(text_lines) {
    std::string text = page;
    for (char &c : text) if (c == '\n') c = ' ';
    b.items(static_cast<double>(text.size()));
    while (b.next()) {
        auto lines = page_font().lines(text, 14, 600);
        bench::keep(&lines);
    }
}

BENCH(text_page) {
    Scene scene;
    scene.text(page_font(), page, {10, 20}, 14, rgb(0x222222));
    draw(b, scene, static_cast<double>(page.size()));
}

static std::string emoji_page() {
    std::string text;
    for (int i = 0; i < 25; i++) text += "😀🚀🌍🎸👍🏽🍕🌈⚽🔥🎉👩‍💻🇧🇷😀🚀🌍🎸👍🏽🍕🌈⚽🔥🎉👩‍💻🇧🇷 नमस्ते हिन्दी\n";
    return text;
}

BENCH(emoji_layout) {
    const std::string text = emoji_page();
    b.items(static_cast<double>(page_font().glyphs(text, {0, 0}, 20).size()));
    while (b.next()) {
        Scene scene;
        scene.text(page_font(), text, {10, 30}, 20, rgb(0x222222));
        bench::keep(&scene);
    }
}

BENCH(emoji_page) {
    Scene scene;
    scene.text(page_font(), emoji_page(), {10, 30}, 20, rgb(0x222222));
    draw(b, scene, static_cast<double>(scene.draws.size()));
}

BENCH(text_page_as_path) {
    Scene scene;
    scene.fill(page_font().text(page, {10, 20}, 14), rgb(0x222222));
    draw(b, scene, static_cast<double>(page.size()));
}

BENCH(group_full) {
    Scene scene;
    scene.begin_group(0.5f);
    scene.fill(frame, rgb(0x336699));
    scene.end_group();
    draw(b, scene, pixels);
}

BENCH(group_clipped_panel) {
    Scene scene;
    scene.begin_group(Path().rounded_rect({200, 100}, {900, 800}, 20));
    scene.fill(frame, rgb(0xf4f4f4));
    scene.text(page_font(), page, {210, 60}, 14, rgb(0x222222));
    scene.end_group();
    draw(b, scene, 900 * 800);
}

BENCH(groups_small_200) {
    Scene scene;
    for (int i = 0; i < 200; i++) {
        Vec2 at = {static_cast<float>(i % 20) * 90 + 50, static_cast<float>(i / 20) * 90 + 50};
        scene.begin_group(0.7f);
        scene.fill(Path().circle(at, 30), rgb(0x336699));
        scene.fill(Path().circle(at + Vec2{15, 15}, 30), rgb(0xffcc00));
        scene.end_group();
    }
    draw(b, scene, 200);
}

BENCH(shadow_panel) {
    Scene scene;
    scene.begin_shadow({{0, 8}, 12, rgb(0, 0.4f)});
    scene.fill(Path().rounded_rect({600, 300}, {500, 400}, 12), rgb(0xffffff));
    scene.end_group();
    draw(b, scene, 500 * 400);
}

BENCH(shadows_100_buttons) {
    Scene scene;
    for (int i = 0; i < 100; i++) {
        scene.begin_shadow({{0, 2}, 3, rgb(0, 0.4f)});
        scene.fill(Path().rounded_rect({static_cast<float>(i % 10) * 180 + 40, static_cast<float>(i / 10) * 100 + 30}, {120, 36}, 6), rgb(0xffffff));
        scene.end_group();
    }
    draw(b, scene, 100);
}

static void blur_all(bench::Bench &b, float blur) {
    Scene scene;
    scene.begin_blur(blur);
    scene.fill(frame, LinearGradient{{0, 0}, {1920, 1080}, {{0, rgb(0x336699)}, {1, rgb(0xffcc00)}}});
    scene.end_group();
    draw(b, scene, pixels);
}
BENCH(blur_full_4) { blur_all(b, 4); }
BENCH(blur_full_20) { blur_all(b, 20); }

BENCH(dashes) {
    Scene scene;
    for (int i = 0; i < 20; i++)
        scene.stroke(Path().circle({960, 540}, 50 + static_cast<float>(i) * 24), {.width = 2, .dashes = {8, 6}}, rgb(0x336699));
    draw(b, scene, 20);
}

static void glass(bench::Bench &b, const Rect &panel) {
    Scene scene;
    scene.fill(frame, LinearGradient{{0, 0}, {1920, 1080}, {{0, rgb(0x336699)}, {1, rgb(0xffcc00)}}});
    scene.blur_behind(Path().rounded_rect(panel.corner, panel.size, 12), 20);
    scene.fill(Path().rounded_rect(panel.corner, panel.size, 12), rgb(0xffffff, 0.4f));
    draw(b, scene, pixels);
}
BENCH(glass_none) { // for comparison
    Scene scene;
    scene.fill(frame, LinearGradient{{0, 0}, {1920, 1080}, {{0, rgb(0x336699)}, {1, rgb(0xffcc00)}}});
    draw(b, scene, pixels);
}
BENCH(glass_panel) { glass(b, {{600, 300}, {500, 400}}); }
BENCH(glass_full) { glass(b, {{0, 0}, {1920, 1080}}); }

// Small text, whose letters are kept from frame to frame: it must look like the path of
// the same text, on the CPU and in what GPUs get.
#include "gpu/tiles.h"
#include "test.h"
#include <algorithm>
#include <cmath>

using namespace gesso;

static const Font &font() {
    static const Font font = Font::system();
    return font;
}

static Image render(const Scene &scene, int width, int height) {
    Image image(width, height, rgb(0xffffff));
    cpu_renderer()->render(scene, image);
    return image;
}

static int difference(const Image &a, const Image &b) {
    int worst = 0;
    for (std::size_t i = 0; i < a.pixels.size(); i++)
        for (int shift = 0; shift < 32; shift += 8)
            worst = std::max(worst, std::abs(static_cast<int>(a.pixels[i] >> shift & 255) - static_cast<int>(b.pixels[i] >> shift & 255)));
    return worst;
}

// How far one letter is from its path, at a place and with a transform.
static int off(std::string_view letter, Vec2 at, float size, const Affine &transform = {}, Vec2 moved = {}, Paint paint = rgb(0), std::optional<Rect> clip = {}) {
    Scene text, path;
    text.clip = path.clip = clip;
    text.text(font(), letter, at, size, paint, transform);
    path.fill(font().text(letter, at + moved, size), paint, transform);
    return difference(render(text, 60, 50), render(path, 60, 50));
}

TEST(letters_look_like_their_paths) {
    for (float size : {7.0f, 14.0f, 33.5f, 48.0f, 60.0f})
        for (Vec2 at : {Vec2{10, 40}, Vec2{10.25f, 40.75f}, Vec2{-4.5f, 20}, Vec2{50, 60.5f}, Vec2{-300, 20}, Vec2{1e20f, 20}})
            for (const char *letter : {"g", "&", "A"}) CHECK(off(letter, at, size) <= 1);
    CHECK(off("g", {10, 30}, 20, Affine::translate({5.5f, 3.25f})) <= 1);
    CHECK(off("g", {0, 0}, 20, Affine::translate({20, 25}) * Affine::rotate(0.7f)) <= 1);
    CHECK(off("g", {0, 0}, 2, Affine::translate({20, 25}) * Affine::scale(8, 12)) <= 1);
    CHECK(off("g", {10, 30}, 30, {}, {}, LinearGradient{{0, 0}, {40, 40}, {{0, rgb(0xff0000)}, {1, rgb(0x0000ff, 0.3f)}}}) <= 1);
    // Other places are moved to the next quarter of a pixel.
    CHECK(off("g", {10.12f, 30.13f}, 20, {}, {-0.12f, 0.12f}) <= 1);
    CHECK(off("g", {10.7f, 30}, 60) == 0); // but not for large text
}

TEST(letters_are_cut_off_by_the_clip) {
    // Both sides, nothing, everything, and then each side alone.
    for (Rect clip : {Rect{{12.5f, 20}, {5, 5.25f}}, Rect{{0, 0}, {60, 50}}, Rect{{40, 0}, {10, 10}}, Rect{{15.5f, 0}, {45, 50}},
                      Rect{{0, 20.5f}, {60, 30}}, Rect{{0, 0}, {15.5f, 50}}, Rect{{0, 0}, {60, 25.5f}}})
        CHECK(off("g", {10, 30}, 24, {}, {}, rgb(0), clip) <= 1);
}

// Draws what GPUs get, with black at first, for tiles that are all masks.
static Image render_masks(gpu::Tiler &tiler, const Scene &scene, int width, int height) {
    gpu::Frame frame;
    tiler.build(scene, width, height, frame);
    Image image(width, height, rgb(0xffffff));
    for (const gpu::Tile &t : frame.tiles) {
        CHECK_EQ(t.count, gpu::is_mask);
        int left = gpu::left_of(t), top = gpu::top_of(t);
        CHECK(left + static_cast<int>(t.width) <= width && top + (t.winding >> 16) <= height);
        for (int y = 0; y < t.winding >> 16; y++)
            for (int x = 0; x < static_cast<int>(t.width); x++) {
                std::uint32_t at = t.first + static_cast<std::uint32_t>(x + y * (t.winding & 65535));
                unsigned alpha = frame.data[at / 4] >> at % 4 * 8 & 255;
                std::uint32_t &p = image.pixels[static_cast<std::size_t>((top + y) * width + left + x)];
                unsigned value = ((p & 255) * (255 - alpha) + 127) / 255;
                p = 0xff000000 | value * 0x10101;
            }
    }
    return image;
}

TEST(gpus_get_the_same_letters) {
    gpu::Tiler tiler;
    Scene scene;
    for (int i = 0; i < 12; i++) scene.text(font(), "Some text, some text.", {-20.3f + 17.4f * static_cast<float>(i), 5 + 9.3f * static_cast<float>(i)}, 14, rgb(0));
    Image want = render(scene, 150, 100);
    for (int frame = 0; frame < 3; frame++) CHECK(difference(render_masks(tiler, scene, 150, 100), want) <= 1);
}

// The mask must be sent although the letter was there before, without it.
TEST(a_letter_is_whole_after_it_was_cut_off) {
    Scene scene, only;
    scene.clip = Rect{{0, 0}, {12, 50}};
    scene.text(font(), "g", {10, 30}, 24, rgb(0));
    only.clip = scene.clip = {};
    scene.text(font(), "g", {30, 30}, 24, rgb(0));
    only.text(font(), "g", {30, 30}, 24, rgb(0));
    gpu::Tiler tiler;
    gpu::Frame frame, want;
    for (int i = 0; i < 2; i++) {
        tiler.build(scene, 60, 50, frame);
        gpu::Tiler().build(only, 60, 50, want);
        CHECK(frame.data == want.data && !want.data.empty());
        CHECK_EQ(frame.tiles.back().first, 0u);
    }
}

// More sizes than are kept, and then the first ones again.
TEST(old_letters_are_forgotten) {
    std::unique_ptr<Renderer> renderer = cpu_renderer();
    Image image(200, 60);
    for (int i = 0; i < 700; i++) {
        Scene scene;
        scene.text(font(), "Zoom", {5, 40}, 5 + static_cast<float>(i % 350) / 10, rgb(0));
        image.clear(rgb(0xffffff));
        renderer->render(scene, image);
        if (i % 50 == 0) CHECK(difference(image, render(scene, 200, 60)) == 0);
    }
}

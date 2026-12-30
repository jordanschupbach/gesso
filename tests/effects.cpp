// Blurs and shadows of groups.
#include "gesso.h"
#include "test.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

using namespace gesso;

static const Color black = rgb(0);

static Image render(const Scene &scene, int width, int height) {
    Image image(width, height);
    cpu_renderer()->render(scene, image);
    return image;
}
static int alpha(const Image &image, int x, int y) { return static_cast<int>(image.at(x, y) >> 24); }

static int difference(const Image &a, const Image &b) {
    int most = 0;
    for (std::size_t i = 0; i < a.pixels.size(); i++)
        for (int shift = 0; shift < 32; shift += 8)
            most = std::max(most, std::abs(static_cast<int>(a.pixels[i] >> shift & 255) - static_cast<int>(b.pixels[i] >> shift & 255)));
    return most;
}

// How much of a rectangle there is at a place, once it is blurred: known exactly. That each pixel
// has the mean of what is in it blurs a little too.
static double exact(const Rect &r, double blur, Vec2 at) {
    auto part = [&](float low, float size, float place) {
        double k = 1 / std::sqrt(2 * (blur * blur + 1 / 12.0)), from = static_cast<double>(low - place), to = from + static_cast<double>(size);
        return (std::erf(to * k) - std::erf(from * k)) / 2;
    };
    return part(r.corner.x, r.size.x, at.x) * part(r.corner.y, r.size.y, at.y);
}

TEST(blur_is_a_gaussian) {
    for (float blur : {1.0f, 2.0f, 5.9f, 6.0f, 8.0f, 13.0f, 30.0f, 77.0f}) {
        const Rect rect = {{60.5f, 70}, {90, 50.25f}};
        Scene scene;
        scene.begin_blur(blur);
        scene.fill(Path().rect(rect.corner, rect.size), black);
        scene.end_group();
        Image image = render(scene, 220, 200);
        double worst = 0;
        for (int y = 0; y < 200; y++)
            for (int x = 0; x < 220; x++) {
                const Vec2 at = {static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f};
                worst = std::max(worst, std::fabs(alpha(image, x, y) - 255 * exact(rect, static_cast<double>(blur), at)));
            }
        // Whole pixels cannot show a narrow one better.
        CHECK_NEAR(worst, 0, 3.4 + 1.5 / static_cast<double>(blur * blur));
    }
}

TEST(blur_keeps_what_is_even) {
    for (float blur : {0.5f, 3.0f, 10.0f, 50.0f}) {
        Scene scene;
        scene.begin_blur(blur);
        scene.fill(Path().rect({-500, -500}, {1000, 1000}), rgb(0x3366cc, 0.8f)); // much of it outside of the image
        scene.end_group();
        Image image = render(scene, 90, 70), even(90, 70, rgb(0x3366cc, 0.8f));
        CHECK(difference(image, even) <= 1);
    }
}

TEST(shadow_is_moved_and_has_its_color) {
    Scene scene;
    scene.begin_shadow({{10, 5}, 0, rgb(0xff0000, 0.5f)});
    scene.fill(Path().rect({10, 10}, {20, 20}), rgb(0x0000ff));
    scene.end_group();
    Image image = render(scene, 60, 50);
    CHECK_EQ(image.at(15, 15), 0xffff0000u);
    CHECK_EQ(image.at(35, 30), 0x80000080u);
    CHECK_EQ(image.at(25, 25), 0xffff0000u); // the shadow is below
    CHECK_EQ(alpha(image, 15, 32), 0);
    CHECK_EQ(alpha(image, 45, 20), 0);
}

TEST(shadow_is_the_same_as_a_blurred_shape) {
    const Path shape = Path().circle({60, 50}, 25);
    for (float blur : {2.0f, 6.0f, 15.0f}) {
        Scene scene, same;
        scene.begin_shadow({{7, -4}, blur, rgb(0x204060, 0.7f)});
        scene.fill(shape, rgb(0xffffff));
        scene.end_group();
        same.begin_group(0.7f);
        same.begin_blur(blur);
        same.fill(shape, rgb(0x204060), Affine::translate({7, -4}));
        same.end_group();
        same.end_group();
        same.fill(shape, rgb(0xffffff));
        CHECK(difference(render(scene, 130, 100), render(same, 130, 100)) <= 2);
    }
}

// What is outside of the image still has a shadow, and is seen when it is blurred.
TEST(effects_reach_over_the_border) {
    for (float blur : {0.0f, 3.0f, 9.0f, 40.0f}) {
        auto draw = [&](Vec2 moved) {
            Scene scene;
            const Affine at = Affine::translate(moved);
            scene.begin_shadow({{80, 60}, blur, black});
            scene.fill(Path().rect({-70, -55}, {60, 40}), rgb(0xff0000), at);
            scene.end_group();
            scene.begin_blur(blur);
            scene.fill(Path().rect({30, -20}, {40, 18}), rgb(0x00ff00), at);
            scene.text(Font::system(), "Outside", {-10, 88}, 24, black, at);
            scene.end_group();
            return scene;
        };
        const Image part = render(draw({}), 80, 60), whole = render(draw({200, 200}), 500, 400);
        Image same(80, 60);
        for (int y = 0; y < 60; y++)
            for (int x = 0; x < 80; x++) same.pixels[static_cast<std::size_t>(y * 80 + x)] = whole.at(x + 200, y + 200);
        CHECK(difference(part, same) <= 3);
        CHECK(alpha(part, 40, 20) > 0);
    }
}

TEST(effects_with_strange_numbers) {
    const float nan = std::numeric_limits<float>::quiet_NaN(), infinite = std::numeric_limits<float>::infinity();
    const Path shape = Path().rect({10, 10}, {20, 20});
    Scene plain;
    plain.fill(shape, black);
    const Image expected = render(plain, 40, 40);
    for (float blur : {0.0f, -5.0f, nan, 0.1f}) {
        Scene scene;
        scene.begin_blur(blur);
        scene.fill(shape, black);
        scene.end_group();
        CHECK_EQ(difference(render(scene, 40, 40), expected), 0);
    }
    for (Vec2 offset : {Vec2{nan, 0}, Vec2{0, infinite}, Vec2{1e30f, 0}, Vec2{5000, 0}, Vec2{-9e4f, 9e4f}}) {
        Scene scene;
        scene.begin_shadow({offset, 5, black});
        scene.fill(shape, black);
        scene.end_group();
        CHECK_EQ(difference(render(scene, 40, 40), expected), 0);
    }
    Scene scene;
    scene.begin_blur(infinite); // as far as possible
    scene.fill(Path().rect({-1e9f, -1e9f}, {2e9f, 2e9f}), black);
    scene.end_group();
    CHECK_EQ(alpha(render(scene, 40, 40), 20, 20), 255);
    render(scene, 1, 1);
}

TEST(effects_are_cut_off_by_the_shape_of_the_group) {
    Scene scene;
    scene.begin_group(Path().rect({0, 0}, {30, 40}), 0.5f);
    scene.draws.back().shadow = Shadow{{10, 0}, 0, black};
    scene.fill(Path().rect({10, 10}, {15, 15}), black);
    scene.end_group();
    Image image = render(scene, 60, 40);
    CHECK_EQ(alpha(image, 28, 15), 128);
    CHECK_EQ(alpha(image, 31, 15), 0);
}

// Glass.

static void backdrop(Scene &scene) {
    scene.fill(Path().rect({0, 0}, {90, 120}), LinearGradient{{0, 0}, {90, 0}, {{0, rgb(0x336699)}, {1, rgb(0xffcc00)}}});
    scene.fill(Path().rect({90, 0}, {70, 120}), rgb(0x00798c));
    scene.fill(Path().circle({80, 60}, 30), rgb(0xd1495b));
}

TEST(blur_behind_is_a_blur_inside_of_the_shape) {
    for (float blur : {2.0f, 5.0f, 7.0f, 14.0f}) {
        Scene sharp, scene, all;
        backdrop(sharp), backdrop(scene);
        scene.blur_behind(Path().rect({60, 40}, {30, 40}), blur);
        all.begin_blur(blur);
        // Repeated outside, so that the border of the image makes little difference here.
        backdrop(all);
        all.end_group();
        const Image before = render(sharp, 160, 120), image = render(scene, 160, 120), blurred = render(all, 160, 120);
        int inside = 0, outside = 0;
        for (int y = 0; y < 120; y++)
            for (int x = 0; x < 160; x++) {
                const bool in = x >= 60 && x < 90 && y >= 40 && y < 80;
                const std::uint32_t a = image.at(x, y), b = in ? blurred.at(x, y) : before.at(x, y);
                for (int shift = 0; shift < 32; shift += 8) {
                    int &most = in ? inside : outside;
                    most = std::max(most, std::abs(static_cast<int>(a >> shift & 255) - static_cast<int>(b >> shift & 255)));
                }
            }
        CHECK(inside <= (blur < 14 ? 1 : 3)); // the last one reaches the border
        CHECK_EQ(outside, 0);
    }
}

TEST(blur_behind_does_not_fade_at_the_border) {
    for (float blur : {0.3f, 1.0f, 5.0f, 9.0f, 40.0f, 300.0f})
        for (Vec2 size : {Vec2{90, 70}, Vec2{1, 1}, Vec2{7, 200}}) {
            const int width = static_cast<int>(size.x), height = static_cast<int>(size.y);
            Scene scene;
            scene.fill(Path().rect({-10, -10}, {500, 500}), rgb(0x3366cc));
            scene.blur_behind(Path().rect({-50, -50}, {500, 500}), blur);
            CHECK(difference(render(scene, width, height), Image(width, height, rgb(0x3366cc))) <= 1);
        }
}

// The image itself is behind as well, and the edge of the shape is smooth.
TEST(blur_behind_reads_the_image) {
    Image image(80, 40, rgb(0xffffff));
    for (int y = 0; y < 40; y++)
        for (int x = 40; x < 80; x++) image.pixels[static_cast<std::size_t>(y * 80 + x)] = 0xff000000u;
    Scene scene;
    scene.blur_behind(Path().rect({0, 10.5f}, {80, 20}), 6);
    cpu_renderer()->render(scene, image);
    CHECK_EQ(image.at(39, 5), 0xffffffffu);
    CHECK_EQ(image.at(40, 5), 0xff000000u);
    const int middle = static_cast<int>(image.at(40, 20) & 255), edge = static_cast<int>(image.at(40, 10) & 255);
    CHECK(middle > 105 && middle < 128);
    CHECK(std::abs(edge * 2 - middle) <= 2);
    CHECK_EQ(alpha(image, 40, 10), 255);
}

// In a group, translucent pixels take the place of the sharp ones instead of covering them.
TEST(blur_behind_in_a_group) {
    Scene scene, same;
    scene.fill(Path().rect({0, 0}, {60, 60}), rgb(0xff0000)); // not behind it
    scene.begin_group();
    scene.draws.back().opacity = 0.999f; // which is still 255
    scene.clip = Rect{{0, 0}, {60, 60}};
    scene.begin_group();
    scene.fill(Path().rect({28, 0}, {4, 60}), black);
    scene.blur_behind(Path().rect({-100, -100}, {300, 300}), 4);
    scene.end_group();
    scene.end_group();
    same.fill(Path().rect({0, 0}, {60, 60}), rgb(0xff0000));
    same.begin_blur(4);
    same.fill(Path().rect({28, -100}, {4, 300}), black);
    same.end_group();
    CHECK(difference(render(scene, 60, 60), render(same, 60, 60)) <= 2);
}

TEST(blur_behind_with_nothing_to_do) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const Path shape = Path().rect({5, 5}, {20, 20});
    Scene plain, scene;
    backdrop(plain), backdrop(scene);
    for (float blur : {0.0f, -3.0f, nan}) scene.blur_behind(shape, blur);
    scene.blur_behind({}, 5);
    scene.blur_behind(Path().rect({500, 500}, {20, 20}), 5);
    scene.blur_behind(shape, 5, Affine::scale(0, 0));
    scene.begin_group(0.5f);
    scene.blur_behind(shape, 5); // of a group that is empty
    scene.end_group();
    scene.clip = Rect{{0, 0}, {4, 4}};
    scene.blur_behind(shape, 5);
    CHECK_EQ(difference(render(plain, 100, 80), render(scene, 100, 80)), 0);
}

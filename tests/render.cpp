// The CPU backend: what ends up in the pixels.
#include "gesso.h"
#include "test.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <random>

using namespace gesso;

static const Color black = rgb(0), white = rgb(0xffffff);

static Image render(const Scene &scene, int width, int height, Color background = {0, 0, 0, 0}) {
    Image image(width, height, background);
    cpu_renderer()->render(scene, image);
    return image;
}
static Image filled(const Path &path, int width, int height, FillRule rule = FillRule::nonzero) {
    Scene scene;
    scene.fill(path, black, {}, rule);
    return render(scene, width, height);
}
static int alpha(const Image &image, int x, int y) { return static_cast<int>(image.at(x, y) >> 24); }
static double area(const Image &image) {
    double sum = 0;
    for (std::uint32_t p : image.pixels) sum += p >> 24;
    return sum / 255;
}

TEST(fill_covers_whole_pixels_exactly) {
    Image image = filled(Path().rect({2, 1}, {3, 2}), 8, 4);
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 8; x++) CHECK_EQ(alpha(image, x, y), x >= 2 && x < 5 && y >= 1 && y < 3 ? 255 : 0);
}

TEST(fill_covers_parts_of_pixels) {
    Image image = filled(Path().rect({0.5f, 0.25f}, {2, 1}), 4, 3);
    CHECK_EQ(alpha(image, 0, 0), 96);  // 0.5 * 0.75
    CHECK_EQ(alpha(image, 1, 0), 191); // 0.75
    CHECK_EQ(alpha(image, 2, 1), 32);  // 0.5 * 0.25
    CHECK_EQ(alpha(image, 3, 0), 0);
    image = filled(Path().move_to({0, 0}).line_to({4, 4}).line_to({0, 4}).close(), 4, 4);
    CHECK_EQ(alpha(image, 1, 1), 128);
    CHECK_EQ(alpha(image, 0, 1), 255);
    CHECK_EQ(alpha(image, 1, 0), 0);
}

TEST(fill_direction_does_not_matter) {
    Path a = Path().move_to({1, 1}).line_to({9, 2}).line_to({4, 8}), b = Path().move_to({4, 8}).line_to({9, 2}).line_to({1, 1});
    CHECK(filled(a, 10, 10).pixels == filled(b, 10, 10).pixels);
}

// Triangles anywhere on and around the canvas, compared with 16 x 16 samples for each pixel.
TEST(fill_agrees_with_samples) {
    std::mt19937 random(1);
    auto coordinate = [&] { return static_cast<float>(random() % 4000) / 100 - 10; };
    for (int round = 0; round < 60; round++) {
        Vec2 p[3];
        for (Vec2 &v : p) v = {coordinate(), coordinate()};
        Image image = filled(Path().move_to(p[0]).line_to(p[1]).line_to(p[2]), 20, 20);
        int worst = 0;
        for (int y = 0; y < 20; y++)
            for (int x = 0; x < 20; x++) {
                int inside = 0;
                for (int s = 0; s < 256; s++) {
                    Vec2 q = {static_cast<float>(x) + (static_cast<float>(s % 16) + 0.5f) / 16,
                              static_cast<float>(y) + (static_cast<float>(s / 16) + 0.5f) / 16};
                    int left = 0;
                    for (int i = 0; i < 3; i++) left += cross(p[(i + 1) % 3] - p[i], q - p[i]) > 0;
                    inside += left == 0 || left == 3;
                }
                worst = std::max(worst, std::abs(alpha(image, x, y) - inside * 255 / 256));
            }
        CHECK(worst <= 16);
    }
}

TEST(fill_clips_at_every_side) {
    CHECK_EQ(area(filled(Path().rect({-100, -100}, {300, 300}), 70, 5)), 350);
    CHECK_EQ(area(filled(Path().rect({-100, 1}, {102, 2}), 70, 5)), 4);
    CHECK_EQ(area(filled(Path().rect({68, 1}, {1e6f, 2}), 70, 5)), 4);
    CHECK_EQ(area(filled(Path().rect({-50, 1}, {40, 2}), 70, 5)), 0);
    CHECK_EQ(area(filled(Path().rect({70, 1}, {40, 2}), 70, 5)), 0);
    CHECK_EQ(area(filled(Path().rect({1, 5}, {40, 2}), 70, 5)), 0);
    // A diamond whose corners are all outside: its edges cross the corners of the canvas.
    CHECK_NEAR(area(filled(Path().move_to({5, -5}).line_to({15, 5}).line_to({5, 15}).line_to({-5, 5}), 10, 10)), 100, 0.01);
}

TEST(fill_rules_differ_where_contours_overlap) {
    Path path = Path().rect({0, 0}, {6, 6}).rect({2, 2}, {2, 2});
    CHECK_EQ(area(filled(path, 6, 6, FillRule::nonzero)), 36);
    CHECK_EQ(area(filled(path, 6, 6, FillRule::evenodd)), 32);
    path = Path().rect({0, 0}, {6, 6}).move_to({2, 2}).line_to({2, 4}).line_to({4, 4}).line_to({4, 2}).close();
    CHECK_EQ(area(filled(path, 6, 6, FillRule::nonzero)), 32); // the other way round: a hole
}

TEST(fill_survives_strange_input) {
    float inf = std::numeric_limits<float>::infinity(), nan = std::numeric_limits<float>::quiet_NaN();
    CHECK_EQ(area(filled(Path(), 4, 4)), 0);
    CHECK_EQ(area(filled(Path().close().close(), 4, 4)), 0);
    CHECK_EQ(area(filled(Path().move_to({1, 1}), 4, 4)), 0);
    CHECK_EQ(area(filled(Path().rect({0, 0}, {nan, 2}), 4, 4)), 0);
    CHECK_EQ(area(filled(Path().circle({0, 0}, inf), 4, 4)), 0);
    CHECK_EQ(area(filled(Path().rect({-1e30f, -1e30f}, {2e30f, 2e30f}), 4, 4)), 16);
    CHECK(filled(Path().circle({0, 0}, 5), 0, 0).pixels.empty());
    CHECK(filled(Path().circle({0, 0}, 5), 0, 3).pixels.empty());
    Scene scene;
    scene.fill(Path().rect({0, 0}, {4, 4}), black, Affine::scale(0));
    scene.stroke(Path().rect({0, 0}, {4, 4}), {.width = -1}, black);
    scene.stroke(Path().rect({0, 0}, {4, 4}), {.width = nan}, black);
    CHECK_EQ(area(render(scene, 4, 4)), 0);
}

TEST(circles_have_the_right_area) {
    double pi = std::numbers::pi;
    CHECK_NEAR(area(filled(Path().circle({50, 50}, 40), 100, 100)), pi * 1600, pi * 1600 * 0.003);
    CHECK_NEAR(area(filled(Path().circle({5, 5}, 0.5f), 10, 10)), pi / 4, 0.25);
    CHECK_NEAR(area(filled(Path().rounded_rect({10, 10}, {60, 40}, 10), 100, 100)), 2400 - (4 - pi) * 100, 3);
}

TEST(transforms_apply_right_to_left) {
    Vec2 p = Affine::translate({10, 0}) * Affine::scale(2) * Vec2{1, 1};
    CHECK(p == (Vec2{12, 2}));
    p = Affine::rotate(std::numbers::pi_v<float> / 2) * Vec2{1, 0};
    CHECK_NEAR(p.x, 0, 1e-6);
    CHECK_NEAR(p.y, 1, 1e-6);
    Affine m = Affine::translate({3, 4}) * Affine::rotate(1) * Affine::scale(2, 5);
    p = m.inverse() * (m * Vec2{7, -2});
    CHECK_NEAR(p.x, 7, 1e-4);
    CHECK_NEAR(p.y, -2, 1e-4);
}

TEST(colors_blend_over_the_image) {
    Scene scene;
    scene.fill(Path().rect({0, 0}, {5, 1}), rgb(0xff0000, 0.5f));
    Image image = render(scene, 5, 1, white);
    for (int x = 0; x < 5; x++) CHECK_EQ(image.at(x, 0), 0xff7f7fffu);
    image = render(scene, 5, 1);
    for (int x = 0; x < 5; x++) CHECK_EQ(image.at(x, 0), 0x80000080u);
}

TEST(later_draws_cover_earlier_ones) {
    Scene scene;
    scene.fill(Path().rect({0, 0}, {2, 1}), black);
    scene.fill(Path().rect({1, 0}, {1, 1}), white);
    Image image = render(scene, 2, 1);
    CHECK_EQ(image.at(0, 0), to_pixel(black));
    CHECK_EQ(image.at(1, 0), to_pixel(white));
}

TEST(linear_gradients_follow_the_transform) {
    Scene scene;
    LinearGradient g = {{0, 0}, {10, 0}, {{0, black}, {1, white}}};
    scene.fill(Path().rect({-5, 0}, {20, 1}), g, Affine::translate({50, 0}) * Affine::scale(10));
    Image image = render(scene, 200, 10);
    CHECK_EQ(image.at(10, 5), to_pixel(black));
    CHECK_EQ(image.at(190, 5), to_pixel(white));
    CHECK_NEAR(image.at(100, 5) & 255, 128, 1);
    CHECK_NEAR(image.at(75, 0) & 255, 65, 1);
}

TEST(radial_gradients_go_from_center_to_radius) {
    Scene scene;
    scene.fill(Path().rect({0, 0}, {100, 100}), RadialGradient{{50, 50}, 40, {{0, white}, {0.5f, white}, {1, black}}});
    Image image = render(scene, 100, 100);
    CHECK_EQ(image.at(50, 50), to_pixel(white));
    CHECK_EQ(image.at(65, 50), to_pixel(white));
    CHECK_EQ(image.at(2, 2), to_pixel(black));
    CHECK_NEAR(image.at(50, 80) & 255, 121, 3); // 30.5 of 40: 0.475 between the stops
}

TEST(gradients_without_length_or_stops) {
    Scene scene;
    scene.fill(Path().rect({0, 0}, {1, 1}), LinearGradient{{3, 3}, {3, 3}, {{0, black}, {1, white}}});
    scene.fill(Path().rect({1, 0}, {1, 1}), RadialGradient{{3, 3}, 0, {{0, black}, {1, white}}});
    scene.fill(Path().rect({2, 0}, {1, 1}), LinearGradient{{0, 0}, {3, 3}, {}});
    Image image = render(scene, 3, 1);
    CHECK_EQ(image.at(0, 0), to_pixel(white));
    CHECK_EQ(image.at(1, 0), to_pixel(white));
    CHECK_EQ(image.at(2, 0), 0u);
}

// The renderer keeps its memory, which must not show in the next image.
TEST(renderer_can_be_used_again) {
    auto renderer = cpu_renderer();
    Scene scene;
    scene.fill(Path().circle({30, 30}, 25), black);
    for (int size : {60, 10, 100, 60}) {
        Image a(size, size), b(size, size);
        renderer->render(scene, a);
        cpu_renderer()->render(scene, b);
        CHECK(a.pixels == b.pixels);
    }
}

TEST(clip_cuts_off_what_is_outside) {
    Scene scene;
    scene.clip = Rect{{2, 1}, {3, 2}};
    scene.fill(Path().rect({-5, -5}, {100, 100}), black, Affine::scale(2)); // which does not scale the clip
    scene.clip.reset();
    scene.fill(Path().rect({7, 3}, {1, 1}), black);
    Image image = render(scene, 8, 4);
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 8; x++) CHECK_EQ(alpha(image, x, y), (x >= 2 && x < 5 && y >= 1 && y < 3) || (x == 7 && y == 3) ? 255 : 0);
}

TEST(clip_can_be_empty_or_strange) {
    float inf = std::numeric_limits<float>::infinity(), nan = std::numeric_limits<float>::quiet_NaN();
    auto clipped = [](Rect clip) {
        Scene scene;
        scene.clip = clip;
        scene.fill(Path().circle({5, 5}, 4), black);
        scene.stroke(Path().move_to({0, 0}).line_to({10, 10}), {.width = 3}, black);
        return area(render(scene, 10, 10));
    };
    CHECK_EQ(clipped({{3, 3}, {0, 5}}), 0);
    CHECK_EQ(clipped({{3, 3}, {5, -1}}), 0);
    CHECK_EQ(clipped({{20, 3}, {5, 5}}), 0);
    CHECK_EQ(clipped({{nan, 0}, {5, 5}}), 0);
    CHECK_EQ(clipped({{-1e30f, -1e30f}, {2e30f, 2e30f}}), clipped({{0, 0}, {10, 10}}));
    CHECK_EQ(clipped({{0, 0}, {inf, inf}}), clipped({{0, 0}, {10, 10}}));
    CHECK_NEAR(clipped({{4.5f, 4.5f}, {1, 1}}), 1.75, 0.01); // two layers that cover a quarter of four pixels
}

// Inside the clip the image must be the same as without it, whatever the shape is.
TEST(clip_changes_nothing_inside) {
    std::mt19937 random(1);
    auto number = [&](int from, int to) { return static_cast<float>(from) + static_cast<float>(random() % 1000) / 1000 * static_cast<float>(to - from); };
    auto place = [&] { return Vec2{number(-20, 80), number(-20, 80)}; };
    int worst = 0, outside = 0;
    for (int round = 0; round < 400; round++) {
        Path path = Path().move_to(place());
        for (int i = 0; i < 6; i++) random() % 2 ? path.line_to(place()) : path.quad_to(place(), place());
        if (random() % 2) path.close().circle(place(), number(1, 40));
        int x0 = static_cast<int>(random() % 40), y0 = static_cast<int>(random() % 40), x1 = x0 + 1 + static_cast<int>(random() % 30), y1 = y0 + 1 + static_cast<int>(random() % 30);
        Scene all, part;
        part.clip = Rect{{static_cast<float>(x0), static_cast<float>(y0)}, {static_cast<float>(x1 - x0), static_cast<float>(y1 - y0)}};
        FillRule rule = random() % 2 ? FillRule::nonzero : FillRule::evenodd;
        Stroke stroke = {.width = number(1, 12), .join = static_cast<Join>(random() % 3), .cap = static_cast<Cap>(random() % 3)};
        for (Scene *scene : {&all, &part}) round % 3 ? scene->fill(path, black, {}, rule) : scene->stroke(path, stroke, black);
        Image a = render(all, 64, 64), b = render(part, 64, 64);
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 64; x++) {
                if (x >= x0 && x < x1 && y >= y0 && y < y1) worst = std::max(worst, std::abs(alpha(a, x, y) - alpha(b, x, y)));
                else outside = std::max(outside, alpha(b, x, y));
            }
    }
    CHECK(worst <= 1);
    CHECK_EQ(outside, 0);
}

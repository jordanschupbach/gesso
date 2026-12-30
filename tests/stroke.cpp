#include "gesso.h"
#include "test.h"
#include <limits>
#include <numbers>
#include <vector>

using namespace gesso;

static const double pi = std::numbers::pi;

static double area(const Path &path, const Stroke &stroke, const Affine &transform = {}) {
    Scene scene;
    scene.stroke(path, stroke, rgb(0), transform);
    Image image(100, 100);
    cpu_renderer()->render(scene, image);
    double sum = 0;
    for (std::uint32_t p : image.pixels) sum += p >> 24;
    return sum / 255;
}

TEST(stroke_caps) {
    Path line = Path().move_to({20, 50}).line_to({70, 50});
    CHECK_NEAR(area(line, {.width = 10}), 500, 0.1);
    CHECK_NEAR(area(line, {.width = 10, .cap = Cap::square}), 600, 0.1);
    CHECK_NEAR(area(line, {.width = 10, .cap = Cap::round}), 500 + pi * 25, 1.5);
}

TEST(stroke_joins) {
    Path corner = Path().move_to({20, 80}).line_to({20, 20}).line_to({80, 20});
    double without = 2 * 60 * 10 - 25; // the two lines overlap in a quarter of the join
    CHECK_NEAR(area(corner, {.width = 10}), without + 25, 0.5);
    CHECK_NEAR(area(corner, {.width = 10, .join = Join::bevel}), without + 12.5, 0.5);
    CHECK_NEAR(area(corner, {.width = 10, .join = Join::round}), without + pi * 25 / 4, 0.5);
    CHECK_NEAR(area(corner, {.width = 10, .miter_limit = 1.4f}), without + 12.5, 0.5);
}

TEST(stroke_closed_contours) {
    CHECK_NEAR(area(Path().rect({20, 20}, {50, 50}), {.width = 10}), 60 * 60 - 40 * 40, 0.1);
    CHECK_NEAR(area(Path().circle({50, 50}, 30), {.width = 10}), pi * (35 * 35 - 25 * 25), 8);
    CHECK_NEAR(area(Path().circle({50, 50}, 5), {.width = 40}), pi * 25 * 25, 12); // wider than the hole
}

TEST(stroke_back_and_forth) {
    Path path = Path().move_to({20, 50}).line_to({70, 50}).line_to({20, 50});
    CHECK_NEAR(area(path, {.width = 10}), 500, 1);
    CHECK_NEAR(area(path, {.width = 10, .join = Join::round}), 500 + pi * 12.5, 2);
}

TEST(stroke_points) {
    Path point = Path().move_to({50, 50}).line_to({50, 50});
    CHECK_EQ(area(point, {.width = 20}), 0);
    CHECK_NEAR(area(point, {.width = 20, .cap = Cap::square}), 400, 0.1);
    CHECK_NEAR(area(point, {.width = 20, .cap = Cap::round}), pi * 100, 3);
}

TEST(stroke_width_is_transformed) {
    Path line = Path().move_to({2, 5}).line_to({7, 5});
    CHECK_NEAR(area(line, {.width = 1}, Affine::scale(10)), 500, 0.1);
    CHECK_NEAR(area(line, {.width = 1}, Affine::scale(10, 2)), 100, 0.1);
    CHECK_NEAR(area(Path().circle({0, 0}, 0.3f), {.width = 0.1f}, Affine::translate({50, 50}) * Affine::scale(100)),
               pi * (35 * 35 - 25 * 25), 8);
}

TEST(dashes_have_their_lengths) {
    const Path line = Path().move_to({10, 50}).line_to({90, 50});
    CHECK_NEAR(area(line, {.width = 4, .dashes = {10, 10}}), 4 * 40, 0.1);
    CHECK_NEAR(area(line, {.width = 4, .dashes = {30, 5}}), 4 * 70, 0.1);             // the last one is cut off
    CHECK_NEAR(area(line, {.width = 4, .dashes = {10}}), 4 * 40, 0.1);                // as 10, 10
    CHECK_NEAR(area(line, {.width = 4, .dashes = {10, 5, 20}}), 4 * 45, 0.1);         // as 10, 5, 20, 10, 5, 20
    CHECK_NEAR(area(line, {.width = 4, .dashes = {60, 60}, .dash_offset = 60}), 4 * 20, 0.1);
    CHECK_NEAR(area(line, {.width = 4, .dashes = {60, 60}, .dash_offset = -20}), 4 * 60, 0.1);
    CHECK_NEAR(area(line, {.width = 4, .dashes = {60, 60}, .dash_offset = 1200040}), 4 * 20, 0.1);
    CHECK_NEAR(area(line, {.width = 2, .dashes = {5, 5}}, Affine::scale(0.5f)), 1 * 20, 0.1); // the transform counts too
}

TEST(dashes_have_caps) {
    const Path line = Path().move_to({10, 50}).line_to({90, 50});
    CHECK_NEAR(area(line, {.width = 4, .cap = Cap::square, .dashes = {10, 10}}), 4 * 4 * 14, 0.1);
    CHECK_NEAR(area(line, {.width = 8, .cap = Cap::round, .dashes = {0, 20}, .dash_offset = -10}), 4 * pi * 16, 3);
    CHECK_NEAR(area(line, {.width = 8, .cap = Cap::square, .dashes = {0, 20}, .dash_offset = -10}, Affine::translate({50, -20}) * Affine::rotate(0.7f)), 4 * 64, 1);
    CHECK_EQ(area(line, {.width = 8, .dashes = {0, 20}}), 0);
}

TEST(dashes_go_around_corners) {
    // Two dashes, one of them around the corner with a join.
    const Path corner = Path().move_to({20, 80}).line_to({20, 20}).line_to({80, 20});
    CHECK_NEAR(area(corner, {.width = 10, .dashes = {30, 15}}), 10 * 90, 1);
    CHECK_NEAR(area(corner, {.width = 10, .dashes = {20, 20}, .dash_offset = -10}), 10 * 60 + 0.0, 1);
    // The start of a closed contour is such a corner too, if the dash there goes on: without the
    // join, a square of 5 x 5 would be missing.
    const Path square = Path().rect({20, 20}, {60, 60});
    CHECK_NEAR(area(square, {.width = 10, .dashes = {40, 20}, .dash_offset = 20}), 4 * 10 * 40, 1);
    CHECK_NEAR(area(square, {.width = 10, .dashes = {1000, 10}}), 70 * 70 - 50 * 50, 0.5); // all of it
    CHECK_NEAR(area(Path().circle({50, 50}, 30), {.width = 6, .dashes = {static_cast<float>(pi) * 5, static_cast<float>(pi) * 5}}), pi * 30 * 6, 3);
}

TEST(dashes_that_make_no_sense) {
    const Path line = Path().move_to({10, 50}).line_to({90, 50});
    const float nan = std::numeric_limits<float>::quiet_NaN(), infinite = std::numeric_limits<float>::infinity();
    for (std::vector<float> dashes : {std::vector<float>{0, 0}, {0}, {-5, 5}, {nan, 5}, {5, infinite}, {1e-9f, 1e-9f}})
        CHECK_NEAR(area(line, {.width = 4, .dashes = dashes}), 4 * 80, 0.1);
    CHECK_NEAR(area(line, {.width = 4, .dashes = {5, 5}, .dash_offset = nan}), 4 * 80, 0.1);
    CHECK_EQ(area(Path(), {.width = 4, .dashes = {5, 5}}), 0);
    CHECK_EQ(area(Path().move_to({50, 50}).close(), {.width = 4, .dashes = {5, 5}}), 0);
}

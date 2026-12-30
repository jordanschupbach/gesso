// What GPUs get: here the shader's formula runs on the CPU, and the result must be
// what the CPU backend draws.
#include "gpu/tiles.h"
#include "test.h"
#include <algorithm>
#include <cmath>
#include <random>

using namespace gesso;

// The same as in src/gpu/shaders/scene.frag
static float coverage(const gpu::Frame &frame, const gpu::Tile &tile, float x, float y) {
    float cover = static_cast<float>(tile.winding);
    for (std::uint32_t i = tile.first; i < tile.first + tile.count; i++) {
        gpu::Edge e = frame.edges[i];
        float y0 = std::clamp(e.y0, y, y + 1), y1 = std::clamp(e.y1, y, y + 1);
        if (y0 == y1) continue;
        float slope = (e.x1 - e.x0) / (e.y1 - e.y0);
        float low = std::min(e.x0, e.x1), high = std::max(e.x0, e.x1);
        float a = x + 1 - std::clamp(e.x0 + (y0 - e.y0) * slope, low, high);
        float b = x + 1 - std::clamp(e.x0 + (y1 - e.y0) * slope, low, high);
        if (a > b) std::swap(a, b);
        float width = b - a, right;
        if (width < 1e-3f) right = std::clamp((a + b) / 2, 0.0f, 1.0f);
        else {
            float c = std::clamp(a, 0.0f, 1.0f), d = std::clamp(b, 0.0f, 1.0f);
            right = ((d - c) * (d + c) / 2 + std::max(b, 1.0f) - std::max(a, 1.0f)) / width;
        }
        cover += (y1 - y0) * right;
    }
    return std::fabs(cover);
}

// The largest difference of any alpha.
static int difference(const Path &path, int width, int height, FillRule rule = FillRule::nonzero,
                      std::optional<Stroke> stroke = {}) {
    Scene scene;
    scene.draws.push_back({path, rgb(0), {}, rule, stroke});
    Image image(width, height);
    cpu_renderer()->render(scene, image);
    gpu::Frame frame;
    gpu::Tiler().build(scene, width, height, frame);
    std::vector<int> alpha(image.pixels.size());
    for (const gpu::Tile &t : frame.tiles) {
        int left = gpu::left_of(t), top = gpu::top_of(t);
        for (int y = top; y < std::min(top + gpu::tile_size, height); y++)
            for (int x = left; x < std::min(left + static_cast<int>(t.width), width); x++) {
                float c = coverage(frame, t, static_cast<float>(x - left), static_cast<float>(y - top));
                if (rule == FillRule::evenodd) c = 1 - std::fabs(c - 2 * std::floor(c / 2) - 1);
                int &a = alpha[static_cast<std::size_t>(y * width + x)];
                if (a) return 1000; // tiles of one shape must not overlap
                a = static_cast<int>(std::min(c, 1.0f) * 255 + 0.5f);
            }
    }
    int worst = 0;
    for (std::size_t i = 0; i < alpha.size(); i++)
        worst = std::max(worst, std::abs(alpha[i] - static_cast<int>(image.pixels[i] >> 24)));
    return worst;
}

TEST(tiles_agree_with_the_cpu) {
    CHECK(difference(Path().rect({0, 0}, {100, 100}), 100, 100) <= 1);
    CHECK(difference(Path().rect({16, 16}, {32, 32}), 100, 100) <= 1);
    CHECK(difference(Path().rect({16.5f, 15.5f}, {40, 33.25f}), 100, 100) <= 1);
    CHECK(difference(Path().circle({50, 50}, 45), 100, 100) <= 1);
    CHECK(difference(Path().circle({50, 50}, 3), 100, 100) <= 1);
    CHECK(difference(Path().circle({50, 50}, 40).circle({70, 50}, 40), 130, 100, FillRule::evenodd) <= 1);
    CHECK(difference(Path().circle({50, 50}, 40), 100, 100, FillRule::nonzero, Stroke{.width = 7}) <= 1);
}

TEST(tiles_agree_outside_of_the_canvas) {
    CHECK(difference(Path().rect({-100, -100}, {300, 300}), 70, 50) <= 1);
    CHECK(difference(Path().rect({-1e30f, -1e30f}, {2e30f, 2e30f}), 70, 50) <= 1);
    CHECK(difference(Path().circle({0, 0}, 40), 70, 50) <= 1);
    CHECK(difference(Path().circle({70, 50}, 40), 70, 50) <= 1);
    CHECK(difference(Path().circle({35, 25}, 1000), 70, 50) <= 1);
    CHECK(difference(Path().move_to({-500, 25}).line_to({35, -500}).line_to({600, 30}).line_to({30, 700}), 70, 50) <= 1);
    CHECK(difference(Path().rect({-50, 10}, {20, 20}), 70, 50) == 0);
    CHECK(difference(Path().rect({80, 10}, {20, 20}), 70, 50) == 0);
}

// Corners on the corners and sides of tiles are where rounding matters most.
TEST(tiles_agree_for_random_polygons) {
    std::mt19937 random(1);
    int worst = 0;
    for (int round = 0; round < 1500; round++) {
        float grid = round % 3 == 0 ? 16.0f : round % 3 == 1 ? 1.0f : 0.01f;
        auto coordinate = [&] {
            return (static_cast<float>(random() % 1000) / 1000 * 200 - 50);
        };
        Path path;
        for (int i = 0; i < 3 + round % 6; i++) {
            Vec2 p = {std::round(coordinate() / grid) * grid, std::round(coordinate() / grid) * grid};
            path.line_to(p);
        }
        worst = std::max(worst, difference(path, 90, 70, round % 2 ? FillRule::evenodd : FillRule::nonzero));
    }
    CHECK(worst <= 1);
}

TEST(tiles_are_joined_when_full) {
    Scene scene;
    scene.fill(Path().rect({-5, -5}, {2000, 2000}), rgb(0));
    gpu::Frame frame;
    gpu::Tiler().build(scene, 1600, 160, frame);
    CHECK_EQ(frame.tiles.size(), 10u); // one for each row
    CHECK_EQ(frame.edges.size(), 0u);
}

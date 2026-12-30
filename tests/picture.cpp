#include "cpu/sampler.h"
#include "gesso.h"
#include "gpu/tiles.h"
#include "test.h"
#include <cmath>
#include <random>
#include <stdexcept>

using namespace gesso;

static Image noise(int width, int height, bool opaque) {
    std::mt19937 random(1);
    Image image(width, height);
    for (std::uint32_t &p : image.pixels) p = scale(random() | 0xff000000u, opaque ? 255 : random() % 256);
    return image;
}

static Image drawn(const Scene &scene, int width, int height, Color background = {0, 0, 0, 0}) {
    Image image(width, height, background);
    cpu_renderer()->render(scene, image);
    return image;
}

TEST(pictures_in_their_own_size_are_exact) {
    for (bool opaque : {true, false}) {
        Picture picture(noise(23, 17, opaque));
        CHECK_EQ(picture.opaque(), opaque);
        Scene scene;
        scene.picture(picture, {4, 3}, picture.size());
        Image image = drawn(scene, 40, 30);
        int wrong = 0;
        for (int y = 0; y < 30; y++)
            for (int x = 0; x < 40; x++)
                wrong += image.at(x, y) != (x >= 4 && x < 27 && y >= 3 && y < 20 ? picture.image().at(x - 4, y - 3) : 0);
        CHECK_EQ(wrong, 0);
    }
}

TEST(pictures_are_mirrored_and_turned) {
    Picture picture(noise(20, 10, true));
    Scene scene;
    scene.fill(Path().rect({0, 0}, {20, 10}), PicturePaint{picture, {20, 0}, {-20, 10}});
    CHECK_EQ(drawn(scene, 20, 10).at(0, 3), picture.image().at(19, 3));
    scene = {};
    scene.picture(picture, {0, 0}, {20, 10}, 1, {0, 1, -1, 0, 10, 0}); // a quarter of a turn
    Image image = drawn(scene, 10, 20);
    CHECK_EQ(image.at(9, 0), picture.image().at(0, 0));
    CHECK_EQ(image.at(2, 15), picture.image().at(15, 7));
}

TEST(pictures_between_their_pixels) {
    Image two(2, 1);
    two.pixels = {to_pixel(rgb(0x000000)), to_pixel(rgb(0xff8000))};
    Scene scene;
    scene.picture(Picture(two), {0, 0}, {8, 1});
    Image image = drawn(scene, 8, 1);
    // The centers of the two are at 2 and 6.
    const unsigned red[] = {0, 0, 32, 96, 159, 223, 255, 255};
    for (int x = 0; x < 8; x++) CHECK_NEAR(image.at(x, 0) & 255, red[x], 1);
}

TEST(pictures_have_an_alpha) {
    Picture white(Image(4, 4, rgb(0xffffff)));
    Scene scene;
    scene.picture(white, {0, 0}, {4, 4}, 0.5f);
    CHECK_EQ(drawn(scene, 4, 4).at(1, 1), 0x80808080u);
    CHECK_EQ(drawn(scene, 4, 4, rgb(0)).at(1, 1), 0xff808080u);
    scene = {};
    scene.picture(white, {0, 0}, {4, 4}, 0);
    CHECK_EQ(drawn(scene, 4, 4).at(1, 1), 0u);
}

TEST(small_pictures_are_the_mean_of_large_ones) {
    // Columns that alternate would become stripes if pixels were left out.
    Image image(600, 400);
    for (std::size_t i = 0; i < image.pixels.size(); i++) image.pixels[i] = i % 600 % 2 ? 0xffffffff : 0xff000000;
    Picture picture(image);
    for (float size : {1.0f, 7.0f, 60.0f, 100.0f, 250.0f}) {
        Scene scene;
        scene.picture(picture, {0, 0}, {size, size});
        Image small = drawn(scene, static_cast<int>(size), static_cast<int>(size));
        for (std::uint32_t p : small.pixels) CHECK_NEAR(p & 255, 128, 1);
    }
}

TEST(levels_of_pictures) {
    Picture picture(noise(5, 3, false));
    CHECK_EQ(picture.levels(), 4); // 5 x 3, 3 x 2, 2 x 1, 1 x 1
    CHECK_EQ(picture.level(1).width, 3);
    CHECK_EQ(picture.level(1).height, 2);
    CHECK_EQ(picture.level(100).pixels.size(), 1u);
    CHECK_EQ(picture.level(1).at(2, 1), picture.image().at(4, 2)); // the corner has no neighbors
    CHECK_EQ(Picture(Image(1, 1)).levels(), 1);
    CHECK_EQ(Picture(Image(1, 1)).level(1).width, 1);
}

// The shortcuts of the sampler must not change anything.
TEST(sampler_agrees_with_the_formula) {
    std::mt19937 random(1);
    auto number = [&](float from, float to) { return from + (to - from) * static_cast<float>(random() % 10001) / 10000; };
    Image image = noise(37, 21, false);
    int worst = 0;
    for (int round = 0; round < 4000; round++) {
        Affine m = {number(-2, 2), number(-2, 2), number(-2, 2), number(-2, 2), number(-60, 60), number(-60, 60)};
        if (round % 4) m.b = 0;
        if (round % 4 == 2) m.a = 1, m.c = 0;
        if (round % 4 == 3) m = {1, 0, 0, 1, std::round(m.e), std::round(m.f)};
        std::uint32_t row[50];
        int start = static_cast<int>(random() % 40), y = static_cast<int>(random() % 40);
        cpu::Sampler(image, m).read(start, y, 50, row);
        for (int i = 0; i < 50; i++) {
            double x = start + i, px = m.a * x + double{m.c} * y + m.e, py = m.b * x + double{m.d} * y + m.f;
            px = std::floor(px * 256 + 0.5) / 256, py = std::floor(py * 256 + 0.5) / 256;
            double s = px - std::floor(px), t = py - std::floor(py);
            auto at = [&](double u, double v, int shift) {
                int column = std::clamp(static_cast<int>(std::floor(u)), 0, 36), line = std::clamp(static_cast<int>(std::floor(v)), 0, 20);
                return static_cast<double>(image.at(column, line) >> shift & 255);
            };
            for (int shift = 0; shift < 32; shift += 8) {
                double want = (at(px, py, shift) * (1 - s) + at(px + 1, py, shift) * s) * (1 - t) + (at(px, py + 1, shift) * (1 - s) + at(px + 1, py + 1, shift) * s) * t;
                worst = std::max(worst, static_cast<int>(std::ceil(std::fabs(want - (row[i] >> shift & 255)) - 0.5)));
            }
        }
    }
    CHECK(worst <= 1);
}

TEST(strange_pictures_do_no_harm) {
    Picture picture(noise(30, 20, true)), nothing(Image(0, 0));
    const float inf = INFINITY, nan = NAN;
    for (float size : {0.0f, 1e-30f, 1e-5f, -3.0f, 1e30f, inf, nan})
        for (float corner : {0.0f, -1e9f, 1e30f, inf, nan})
            for (float alpha : {1.0f, nan}) {
                Scene scene;
                scene.fill(Path().rect({0, 0}, {50, 50}), PicturePaint{picture, {corner, 0}, {size, 10}, alpha});
                scene.fill(Path().rect({0, 0}, {50, 50}), PicturePaint{nothing, {corner, 0}, {size, 10}, alpha});
                scene.picture(picture, {corner, corner}, {size, size}, alpha, Affine::rotate(1));
                drawn(scene, 50, 50);
                gpu::Frame frame;
                gpu::Tiler().build(scene, 50, 50, frame);
            }
    bool refused = false;
    try {
        Picture(Image(65536, 1));
    } catch (const std::runtime_error &) {
        refused = true;
    }
    CHECK(refused);
}

// Plays the part of a backend: every picture must be where its shape says, whatever was drawn before.
TEST(gpus_keep_pictures) {
    std::mt19937 random(3);
    for (std::uint32_t limit : {1u << 26, 40000u, 3000u, 1u}) {
        std::vector<Picture> pictures;
        for (int i = 0; i < 40; i++) {
            Image image(1 + static_cast<int>(random() % 90), 1 + static_cast<int>(random() % 90), rgb(random() & 0xffffff));
            pictures.emplace_back(image);
        }
        gpu::Tiler tiler;
        tiler.limit_kept(limit);
        std::vector<std::uint32_t> kept;
        int wrong = 0;
        std::size_t uploads = 0, uses = 0, in_kept = 0;
        for (int frame = 0; frame < 300; frame++) {
            if (frame % 7 == 0) pictures[random() % 40] = Picture(Image(50, 50, rgb(random() & 0xffffff)));
            Scene scene;
            std::vector<const Picture *> drawn;
            for (int i = 0; i < 12; i++) {
                const Picture &p = pictures[static_cast<std::size_t>(frame / 20 + i * i) % 40];
                scene.picture(p, {static_cast<float>(i) * 100, 0}, p.size());
                drawn.push_back(&p);
            }
            gpu::Frame f;
            tiler.build(scene, 1200, 100, f);
            CHECK(f.kept_size <= limit);
            if (frame % 50 == 49) continue; // a backend that failed
            if (kept.size() != f.kept_size) kept.assign(f.kept_size, 0);
            for (const auto &u : f.uploads) {
                kept[u.place] = static_cast<std::uint32_t>(u.image->width | u.image->height << 16);
                std::copy(u.image->pixels.begin(), u.image->pixels.end(), kept.begin() + u.place + 1);
            }
            tiler.finished();
            uploads += f.uploads.size();
            for (std::size_t i = 0; i < drawn.size(); i++) {
                const gpu::Shape &shape = f.shapes[i];
                const Image &image = drawn[i]->image();
                uses++, in_kept += shape.kind >> 3 & 1;
                const std::uint32_t *at = (shape.kind & 8 ? kept : f.data).data() + shape.color;
                wrong += at[0] != static_cast<std::uint32_t>(image.width | image.height << 16);
                for (std::size_t k : {std::size_t{0}, image.pixels.size() - 1}) wrong += at[1 + k] != image.pixels[k];
            }
        }
        CHECK_EQ(wrong, 0);
        if (limit > 30000) CHECK(in_kept > uses * 8 / 10 && uploads < uses / 5);
        if (limit == 1) CHECK_EQ(in_kept, 0u);
    }
}

TEST(only_copies_of_a_picture_share_its_id) {
    Picture a(Image(1, 1)), b(Image(1, 1)), copy = a;
    CHECK(a.id() == copy.id() && a.id() != b.id());
}

// GPUs only get what is seen, and each part once.
TEST(gpus_get_the_part_of_a_picture_that_is_seen) {
    Picture large(Image(4000, 3000, rgb(0))), small(Image(20, 20, rgb(0)));
    auto size = [](const Scene &scene) {
        gpu::Frame frame;
        gpu::Tiler().build(scene, 320, 240, frame);
        return frame.data.size();
    };
    Scene scene;
    scene.picture(large, {-1000, -1000}, large.size());
    CHECK(size(scene) < 325 * 245);
    scene.picture(large, {-1000, -1000}, large.size(), 0.5f);
    CHECK(size(scene) < 325 * 245);
    scene = {};
    scene.picture(large, {0, 0}, {320, 240}); // the level with 500 x 375 pixels
    CHECK(size(scene) < 501 * 376);
    scene = {};
    for (int i = 0; i < 100; i++) scene.picture(small, {static_cast<float>(i) * 3.3f, 7}, {20, 20});
    CHECK_EQ(size(scene), 401u);
    // Many parts are never more than two times the whole.
    Picture sheet(Image(1000, 1000, rgb(0)));
    scene = {};
    for (int i = 0; i < 500; i++) {
        float x = static_cast<float>(i % 30) * 30, y = static_cast<float>(i / 30) * 50;
        scene.fill(Path().rect({100, 100}, {30, 50}), PicturePaint{sheet, {100 - x, 100 - y}, sheet.size()});
    }
    CHECK(size(scene) < 2100000);
}

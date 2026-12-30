// Groups: several draws that are shown as one, with an opacity or inside a shape.
#include "gesso.h"
#include "gpu/tiles.h"
#include "test.h"
#include <algorithm>
#include <cstdlib>
#include <limits>
#include <random>

using namespace gesso;

static const Color black = rgb(0), red = rgb(0xff0000), blue = rgb(0x0000ff);

static Image render(const Scene &scene, int width = 60, int height = 40, Color background = {0, 0, 0, 0}) {
    Image image(width, height, background);
    cpu_renderer()->render(scene, image);
    return image;
}
static int alpha(const Image &image, int x, int y) { return static_cast<int>(image.at(x, y) >> 24); }

// The largest difference of any channel.
static int difference(const Image &a, const Image &b) {
    int most = 0;
    for (std::size_t i = 0; i < a.pixels.size(); i++)
        for (int shift = 0; shift < 32; shift += 8)
            most = std::max(most, std::abs(static_cast<int>(a.pixels[i] >> shift & 255) - static_cast<int>(b.pixels[i] >> shift & 255)));
    return most;
}

TEST(group_parts_do_not_shine_through) {
    Scene scene;
    scene.begin_group(0.5f);
    scene.fill(Path().rect({0, 0}, {30, 30}), red);
    scene.fill(Path().rect({20, 20}, {30, 20}), blue);
    scene.end_group();
    Image image = render(scene);
    CHECK_EQ(image.at(10, 10), 0x80000080u);
    CHECK_EQ(image.at(25, 25), 0x80800000u); // only blue, where both are
    CHECK_EQ(image.at(55, 5), 0u);
}

TEST(group_is_shown_inside_a_shape) {
    const Path circle = Path().circle({30, 20}, 15), rings = Path().circle({5, 5}, 5).circle({5, 5}, 3);
    const Affine turned = Affine::translate({3, 2}) * Affine::rotate(0.3f) * Affine::scale(3);
    Scene scene, same;
    scene.begin_group(circle);
    scene.fill(Path().rect({-10, -10}, {100, 100}), red);
    scene.end_group();
    scene.begin_group(rings, 0.5f, turned, FillRule::evenodd);
    scene.fill(Path().rect({-10, -10}, {100, 100}), blue);
    scene.end_group();
    same.fill(circle, red);
    same.fill(rings, rgb(0x0000ff, 0.5f), turned, FillRule::evenodd);
    CHECK(difference(render(scene), render(same)) <= 1);
}

TEST(group_can_be_shown_inside_a_stroke_or_text) {
    Scene scene, same;
    same.stroke(Path().circle({30, 20}, 12), {.width = 5}, red);
    same.text(Font::system(), "g", {5, 30}, 60, blue); // so large that it is a path
    for (Scene::Draw draw : same.draws) {
        const Paint paint = draw.paint;
        draw.kind = Scene::Draw::Kind::clipped_group;
        scene.draws.push_back(draw);
        scene.fill(Path().rect({0, 0}, {60, 40}), paint);
        scene.end_group();
    }
    CHECK(difference(render(scene), render(same)) <= 1);
}

TEST(groups_in_groups) {
    Scene scene;
    scene.begin_group(0.5f);
    scene.begin_group(Path().rect({10, 10}, {20, 20}));
    scene.begin_group(Path().rect({20, 5}, {20, 20}), 0.5f);
    scene.fill(Path().rect({0, 0}, {60, 40}), black);
    scene.end_group();
    scene.end_group();
    scene.fill(Path().rect({50, 0}, {5, 5}), black);
    scene.end_group();
    scene.fill(Path().rect({0, 30}, {5, 5}), black);
    Image image = render(scene);
    CHECK_EQ(alpha(image, 25, 15), 64);
    CHECK_EQ(alpha(image, 15, 15), 0);
    CHECK_EQ(alpha(image, 35, 15), 0);
    CHECK_EQ(alpha(image, 25, 27), 0);
    CHECK_EQ(alpha(image, 52, 2), 128);
    CHECK_EQ(alpha(image, 2, 32), 255);
}

TEST(groups_that_show_nothing) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const Path all = Path().rect({0, 0}, {60, 40});
    auto fill_inside = [&](auto begin) {
        Scene scene;
        begin(scene);
        scene.fill(all, red);
        scene.begin_group(all); // which must not be taken for the end of the first
        scene.fill(all, red);
        scene.end_group();
        scene.fill(all, red);
        scene.end_group();
        scene.fill(Path().rect({0, 0}, {5, 5}), black);
        Image image = render(scene);
        gpu::Frame frame;
        gpu::Tiler().build(scene, 60, 40, frame);
        CHECK_EQ(frame.passes.size(), 1u);
        CHECK_EQ(frame.tiles.size(), 1u);
        return alpha(image, 2, 2) == 255 && alpha(image, 30, 20) == 0;
    };
    CHECK(fill_inside([](Scene &s) { s.begin_group(0.0f); }));
    CHECK(fill_inside([](Scene &s) { s.begin_group(-1); }));
    CHECK(fill_inside([&](Scene &s) { s.begin_group(nan); }));
    CHECK(fill_inside([](Scene &s) { s.begin_group(Path()); }));
    CHECK(fill_inside([](Scene &s) { s.begin_group(Path().rect({100, 0}, {5, 5})); }));
    CHECK(fill_inside([&](Scene &s) { s.begin_group(Path().rect({nan, 0}, {5, 5})); }));
    CHECK(fill_inside([&](Scene &s) { s.begin_group(all, 1, Affine::scale(0)); }));
}

TEST(groups_without_an_end_and_ends_without_a_group) {
    Scene scene;
    scene.end_group();
    scene.fill(Path().rect({0, 0}, {5, 5}), black);
    scene.begin_group(0.5f);
    scene.begin_group(0.5f);
    scene.fill(Path().rect({10, 0}, {5, 5}), black);
    Image image = render(scene);
    CHECK_EQ(alpha(image, 2, 2), 255);
    CHECK_EQ(alpha(image, 12, 2), 64);
}

TEST(groups_are_cut_off_by_the_clip) {
    Scene scene;
    scene.clip = Rect{{10, 10}, {20, 20}};
    scene.begin_group();
    scene.clip.reset();
    scene.fill(Path().rect({0, 0}, {60, 40}), black);
    scene.end_group();
    Image image = render(scene);
    CHECK_EQ(alpha(image, 15, 15), 255);
    CHECK_EQ(alpha(image, 5, 15), 0);
    CHECK_EQ(alpha(image, 15, 35), 0);
}

// A group must look like a picture of what is in it, whatever that is.
TEST(groups_look_like_pictures_of_them) {
    std::mt19937 random(1);
    auto number = [&](float from, float to) { return from + (to - from) * static_cast<float>(random() % 10001) / 10000; };
    auto place = [&] { return Vec2{number(-20, 120), number(-20, 100)}; };
    const Font font = Font::system();
    auto renderer = cpu_renderer(); // the same for all, so that nothing may be left in its layers
    int worst = 0;
    for (int round = 0; round < 300; round++) {
        Scene part;
        for (int i = 0; i < 4; i++) {
            Paint paint = rgb(random() & 0xffffff, number(0.2f, 1));
            if (i == 1) paint = LinearGradient{place(), place(), {{0, rgb(random() & 0xffffff)}, {1, rgb(random() & 0xffffff, 0.5f)}}};
            if (i == 3) part.text(font, "Group", place(), number(8, 60), paint);
            else part.fill(Path().line_to(place()).line_to(place()).line_to(place()).line_to(place()), paint);
        }
        Image picture(100, 80);
        renderer->render(part, picture);

        const float opacity = number(0.1f, 1.2f);
        const Path shape = round % 3 ? Path().circle(place(), number(5, 80)) : Path().rect({0, 0}, {100, 80});
        Scene scene, same;
        if (round % 3) scene.begin_group(shape, opacity);
        else scene.begin_group(opacity);
        scene.draws.insert(scene.draws.end(), part.draws.begin(), part.draws.end());
        scene.end_group();
        same.fill(shape, PicturePaint{Picture(std::move(picture)), {0, 0}, {100, 80}, std::min(opacity, 1.0f)});
        Image a(100, 80, rgb(0x336699)), b = a;
        renderer->render(scene, a);
        renderer->render(same, b);
        worst = std::max(worst, difference(a, b));
    }
    CHECK(worst <= 2); // where the group makes no difference, colors are rounded fewer times
}

TEST(groups_become_passes) {
    Scene scene;
    scene.fill(Path().rect({0, 0}, {20, 20}), black);
    scene.begin_group(0.5f);
    scene.fill(Path().rect({100, 100}, {20, 20}), black);
    scene.begin_group(Path().rect({110, 110}, {500, 5}));
    scene.fill(Path().rect({0, 0}, {900, 900}), black);
    scene.end_group();
    scene.end_group();
    scene.begin_group(); // makes no difference
    scene.fill(Path().rect({0, 0}, {20, 20}), black);
    scene.end_group();
    gpu::Frame frame;
    gpu::Tiler().build(scene, 1000, 1000, frame);
    CHECK_EQ(frame.layers, 2);
    const int layers[] = {0, 1, 2, 1, 0};
    CHECK_EQ(frame.passes.size(), 5u);
    std::uint32_t next = 0;
    for (std::size_t i = 0; i < std::min<std::size_t>(frame.passes.size(), 5); i++) {
        const gpu::Pass &p = frame.passes[i];
        CHECK_EQ(p.layer, layers[i]);
        CHECK_EQ(p.clear, i == 1 || i == 2);
        CHECK_EQ(p.first, next);
        next = p.first + p.count;
        if (p.layer == 2) CHECK(p.area.left == 96 && p.area.top == 96 && p.area.right == 624 && p.area.bottom == 128);
    }
    CHECK_EQ(next, frame.tiles.size());
}

// What shaders cannot read must never be the source of a pass.
TEST(tiles_do_not_read_the_target_if_that_is_impossible) {
    Scene scene;
    scene.end_group(); // of nothing
    scene.fill(Path().circle({50, 50}, 40), rgb(0x336699));
    scene.begin_group(); // makes no difference
    scene.blur_behind(Path().rect({20, 20}, {50, 50}), 10);
    scene.end_group();
    scene.end_group();
    scene.fill(Path().circle({70, 50}, 40), rgb(0x336699));
    for (bool possible : {true, false}) {
        gpu::Frame frame;
        gpu::Tiler().build(scene, 200, 100, frame, possible);
        CHECK_EQ(frame.reads_target, possible);
        CHECK_EQ(frame.layers, possible ? 2 : 3);
        int reads = 0, replaces = 0;
        for (const gpu::Pass &pass : frame.passes) {
            reads += pass.source == 0, replaces += pass.replace;
            CHECK(pass.source != pass.layer);
        }
        CHECK_EQ(reads, possible ? 1 : 0);
        CHECK_EQ(replaces, 1);
    }
    scene.draws.erase(scene.draws.begin() + 3); // the blur
    gpu::Frame frame;
    gpu::Tiler().build(scene, 200, 100, frame, false);
    CHECK_EQ(frame.layers, 0);
}

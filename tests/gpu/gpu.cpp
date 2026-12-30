// Draws the same on a GPU and with the CPU renderer, and compares.
// Usage: gpu vulkan|opengl|direct3d [DEVICE...]. Without names, it takes all that are not
// the CPU.
#include "../memory_window.h"
#include "direct3d_checks.h"
#include "gesso.h"
#include "gpu/library.h"
#include "opengl/api.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <random>

using namespace gesso;

static int failures;

static void compare(const char *what, const std::vector<std::uint32_t> &a, const std::vector<std::uint32_t> &b, int limit) {
    int worst = 0;
    std::size_t off = 0;
    for (std::size_t i = 0; i < a.size(); i++) {
        int most = 0;
        for (int shift = 0; shift < 32; shift += 8)
            most = std::max(most, std::abs(static_cast<int>(a[i] >> shift & 255) - static_cast<int>(b[i] >> shift & 255)));
        worst = std::max(worst, most);
        off += most > 1;
    }
    bool ok = worst <= limit && a.size() == b.size();
    if (!ok) failures++;
    std::printf("  %-22s largest difference %d, %zu of %zu pixels by more than 1%s\n", what, worst, off, a.size(), ok ? "" : ": FAILED");
}

static Picture noise(std::mt19937 &random, int width, int height, bool opaque) {
    Image image(width, height);
    for (std::uint32_t &p : image.pixels) p = to_pixel(rgb(random() & 0xffffff, opaque ? 1 : static_cast<float>(random() % 256) / 255));
    return Picture(std::move(image));
}

// Everything that a scene can have, at random.
static Scene random_scene(unsigned seed, int count, float width, float height, bool opaque) {
    std::mt19937 random(seed);
    auto number = [&](float from, float to) { return from + (to - from) * static_cast<float>(random() % 10001) / 10000; };
    auto place = [&] { return Vec2{number(-0.2f, 1.2f) * width, number(-0.2f, 1.2f) * height}; };
    auto color = [&] { return rgb(random() & 0xffffff, opaque ? 1 : number(0.1f, 1)); };
    const Picture pictures[] = {noise(random, 300, 200, opaque), noise(random, 7, 13, opaque), noise(random, 1, 1, opaque)};
    Scene scene;
    for (int i = 0; i < count; i++) {
        Path path;
        switch (random() % 5) {
        case 0: path.rect(place(), {number(1, 200), number(1, 200)}); break;
        case 1: path.circle(place(), number(0.5f, 100)); break;
        case 2: path.rounded_rect(place(), {number(1, 200), number(1, 200)}, number(1, 30)); break;
        case 3: for (int k = 0; k < 7; k++) path.line_to(place()); break;
        case 4: path.move_to(place()).cubic_to(place(), place(), place()).quad_to(place(), place()); break;
        }
        Paint paint = color();
        std::vector<Stop> stops = {{0, color()}, {number(0.1f, 0.9f), color()}, {1, color()}};
        if (random() % 4 == 0) paint = LinearGradient{place(), place(), stops};
        else if (random() % 4 == 0) paint = RadialGradient{place(), number(10, 300), stops};
        if (random() % 5 == 0) paint = PicturePaint{pictures[random() % 3], place(), {number(-300, 300), number(-300, 300)}, opaque ? 1 : number(0, 1)};
        Affine transform = random() % 3 ? Affine{} : Affine::translate(place()) * Affine::rotate(number(0, 6)) *
                                                         Affine::scale(number(0.2f, 1.5f), number(0.2f, 1.5f));
        scene.clip.reset();
        if (random() % 4 == 0) scene.clip = Rect{place(), {number(0, 300), number(0, 300)}};
        if (random() % 3 == 0)
            scene.stroke(path, {.width = number(0.2f, 20), .join = static_cast<Join>(random() % 3), .cap = static_cast<Cap>(random() % 3),
                                .dashes = i % 3 ? std::vector<float>() : std::vector<float>{number(0, 40), number(1, 40)}}, paint, transform);
        else scene.fill(path, paint, transform, random() % 2 ? FillRule::nonzero : FillRule::evenodd);
    }
    return scene;
}

// Puts groups around parts of the scene, also into each other, and some without an end.
static Scene with_groups(const Scene &scene, unsigned seed, float width, float height, bool effects = false, bool glass = false) {
    std::mt19937 random(seed);
    auto number = [&](float from, float to) { return from + (to - from) * static_cast<float>(random() % 10001) / 10000; };
    auto place = [&] { return Vec2{number(-0.1f, 1.1f) * width, number(-0.1f, 1.1f) * height}; };
    Scene result;
    for (const Scene::Draw &draw : scene.draws) {
        result.clip.reset();
        if (random() % 8 == 0) result.clip = Rect{place(), {number(50, 400), number(50, 400)}};
        switch (random() % 16) {
        case 0: result.begin_group(number(0, 1.1f)); break;
        case 1: result.begin_group(Path().circle(place(), number(1, 250)), number(0, 2)); break;
        case 2: result.begin_group(Path().line_to(place()).line_to(place()).line_to(place()).line_to(place()).line_to(place()), 1,
                                   Affine::rotate(number(-0.1f, 0.1f)), FillRule::evenodd); break;
        case 3: case 4: case 5: result.end_group(); break;
        }
        if (effects && !result.draws.empty() && (result.draws.back().kind == Scene::Draw::Kind::group || result.draws.back().kind == Scene::Draw::Kind::clipped_group)) {
            Scene::Draw &group = result.draws.back();
            const int kind = static_cast<int>(random() % 4);
            if (kind != 1) group.shadow = Shadow{{number(-30, 30), number(-30, 30)}, random() % 3 ? number(0, 20) : 0, rgb(random() & 0xffffff, number(0.3f, 1))};
            if (kind != 0) group.blur = random() % 2 ? number(0, 5) : number(5, 40);
            if (group.opacity > 0.2f) group.opacity = 1;
        }
        result.draws.push_back(draw);
        if (glass && random() % 10 == 0) result.blur_behind(random() % 2 ? Path().circle(place(), number(1, 250)) : Path().rect(place(), {number(0, 300), number(0, 300)}),
                                                            random() % 2 ? number(0, 5) : number(5, 40), Affine::rotate(number(-0.1f, 0.1f)));
    }
    return result;
}

static void test(Renderer &gpu) {
    std::printf("%s\n", gpu.name().c_str());
    auto cpu = cpu_renderer();
    auto both = [&](const char *what, const Scene &scene, int width, int height, int limit) {
        Image a(width, height, rgb(0x336699, 0.7f)), b = a;
        cpu->render(scene, a);
        gpu.render(scene, b);
        compare(what, a.pixels, b.pixels, limit);
    };
    both("nothing", {}, 100, 50, 0);
    both("one pixel", random_scene(1, 5, 1, 1, true), 1, 1, 3);
    both("opaque", random_scene(2, 200, 500, 400, true), 500, 400, 3);
    // Each layer is rounded to 8 bits, and these are a hundred on top of each other.
    both("transparent", random_scene(3, 200, 517, 403, false), 517, 403, 5);
    both("large", random_scene(4, 100, 2500, 1500, false), 2500, 1500, 5);
    both("many small", random_scene(5, 3000, 700, 700, true), 700, 700, 3);
    Scene text;
    Font font = Font::system();
    for (int i = 0; i < 30; i++) text.fill(font.text("Text: 0123 &@ gjpqy", {5, 12 + static_cast<float>(i) * 13}, 7 + static_cast<float>(i)), rgb(0x336699));
    both("text as a path", text, 500, 400, 3);
    text = {};
    for (int i = 0; i < 30; i++) { // some of it outside, cut off, turned, or with a gradient
        text.clip.reset();
        if (i % 5 == 1) text.clip = Rect{{30.5f, 0}, {300, 380.25f}};
        Paint paint = rgb(0x336699, i % 4 ? 1.0f : 0.5f);
        if (i % 7 == 2) paint = LinearGradient{{0, 0}, {400, 0}, {{0, rgb(0xff0000)}, {1, rgb(0x00ff00)}}};
        Affine turn = i % 6 == 3 ? Affine::rotate(0.2f) : Affine();
        text.text(font, "Text: 0123 &@ gjpqy", {static_cast<float>(i * 7 % 60) - 30.3f, 2 + static_cast<float>(i) * 13.6f}, 7 + static_cast<float>(i) * 1.6f, paint, turn);
    }
    both("text", text, 500, 400, 3);
    both("text, from the last frame", text, 500, 400, 3);
    std::mt19937 random(8);
    Picture photo = noise(random, 1200, 900, true), sprite = noise(random, 20, 30, false);
    Scene exact, small, turned;
    exact.picture(photo, {-100, -50}, photo.size());
    exact.picture(sprite, {30, 40}, sprite.size());
    both("pictures as they are", exact, 500, 400, 1);
    for (int i = 0; i < 400; i++) small.picture(sprite, {static_cast<float>(i % 25) * 21.3f - 9, static_cast<float>(i / 25) * 27.1f - 9}, {20, 30}, 0.7f);
    small.picture(photo, {250, 200}, {200, 150});
    both("small pictures", small, 500, 400, 3);
    for (int i = 0; i < 3; i++) both("kept pictures", small, 500, 400, 3); // now in the memory of the GPU
    for (int i = 0; i < 6; i++) { // more and more, so that the memory has to grow
        for (int k = 0; k < 3; k++) small.picture(noise(random, 900, 700, false), {static_cast<float>(i * 70), static_cast<float>(k * 90)}, {300, 200});
        both("more pictures", small, 500, 400, 3);
        both("more pictures", small, 500, 400, 3);
    }
    turned.fill(Path().circle({250, 200}, 180), PicturePaint{photo, {50, 50}, {400, 300}}, Affine::rotate(0.1f));
    turned.text(font, "Picture", {60, 200}, 40, PicturePaint{sprite, {0, 0}, {400, 300}});
    both("turned pictures", turned, 500, 400, 3);
    for (unsigned seed = 0; seed < 4; seed++) both("groups", with_groups(random_scene(20 + seed, 120, 500, 400, false), seed, 500, 400), 500, 400, 5);
    both("groups, larger", with_groups(random_scene(30, 100, 1300, 900, true), 30, 1300, 900), 1300, 900, 5);
    both("groups with text", with_groups(text, 31, 500, 400), 500, 400, 3);
    both("groups with pictures", with_groups(small, 32, 500, 400), 500, 400, 5);
    for (unsigned seed = 0; seed < 5; seed++)
        both("effects", with_groups(random_scene(40 + seed, 120, 500, 400, false), seed, 500, 400, true), 500, 400, 5);
    both("effects, larger", with_groups(random_scene(50, 100, 1300, 900, true), 50, 1300, 900, true), 1300, 900, 5);
    both("effects with text", with_groups(text, 51, 500, 400, true), 500, 400, 5);
    both("effects with pictures", with_groups(small, 52, 500, 400, true), 500, 400, 5);
    for (unsigned seed = 0; seed < 5; seed++)
        both("glass", with_groups(random_scene(60 + seed, 120, 500, 400, seed % 2), seed, 500, 400, seed > 2, true), 500, 400, 5);
    both("glass, larger", with_groups(random_scene(70, 100, 1300, 900, true), 50, 1300, 900, true, true), 1300, 900, 5);
    both("glass with pictures", with_groups(small, 71, 500, 400, true, true), 500, 400, 5);
    for (float blur : {0.7f, 4.0f, 12.0f, 60.0f, 300.0f}) {
        Scene glass;
        glass.picture(photo, {-100, -50}, {1500, 1100});
        glass.blur_behind(Path().rounded_rect({-20, 30}, {300, 200}, 30), blur);
        glass.blur_behind(Path().circle({400, 300}, 140), blur);
        glass.fill(Path().circle({400, 300}, 140), rgb(0xffffff, 0.4f));
        both(("one glass, blur " + std::to_string(static_cast<int>(blur))).c_str(), glass, 500, 400, 3);
    }
    for (float blur : {0.0f, 0.7f, 4.0f, 12.0f, 60.0f, 300.0f}) {
        Scene panels;
        for (int i = 0; i < 4; i++) { // each one over a side of the image
            const Vec2 at = {static_cast<float>(i % 2 ? 470 : -170), static_cast<float>(i / 2 ? 330 : -120)};
            panels.begin_shadow({{12.5f, 9}, blur, rgb(0x102030, 0.6f)});
            panels.fill(Path().rounded_rect(at, {200, 180}, 16), rgb(0xf0f0f0));
            panels.end_group();
        }
        panels.begin_blur(blur);
        panels.picture(photo, {120, 90}, {260, 200});
        panels.end_group();
        both(("panels, blur " + std::to_string(static_cast<int>(blur))).c_str(), panels, 500, 400, 5);
        Scene one;
        one.begin_shadow({{12.5f, 9}, blur, rgb(0x102030)});
        one.fill(Path().rounded_rect({100, 80}, {200, 180}, 16), rgb(0xf0f0f0, 0.5f));
        one.end_group();
        both("one shadow", one, 500, 400, 2);
    }
    Scene letters;
    letters.text(font, "Clip", {20, 250}, 200, rgb(0));
    letters.draws[0].kind = Scene::Draw::Kind::clipped_group;
    letters.picture(photo, {0, 0}, {500, 400});
    both("group in letters", letters, 500, 400, 3);
    Scene outside;
    outside.fill(Path().rect({-50, -50}, {10, 10}), rgb(0));
    both("outside", outside, 100, 50, 0);

    // In windows, with both orders of colors, and after a change of size.
    for (int i = 0; i < 4; i++) {
        bool bgra = i & 1;
        MemoryWindow a(300 + 100 * i, 200, bgra), b(300 + 100 * i, 200, bgra);
        Scene scene = with_groups(random_scene(6, 50, 500, 200, true), 6, 500, 200, i > 1);
        cpu->show(scene, rgb(0xfaf6ee), a);
        gpu.show(scene, rgb(0xfaf6ee), b);
        if (bgra)
            for (std::uint32_t &p : b.shown) p = (p & 0xff00ff00) | (p & 255) << 16 | (p >> 16 & 255);
        compare(bgra ? "window, bgra" : "window, rgba", a.shown, b.shown, 3);
    }

    // An error must not break the renderer.
    try {
        Image huge(40000, 1);
        gpu.render({}, huge);
        std::printf("  a huge image was accepted: FAILED\n"), failures++;
    } catch (const std::runtime_error &) {
    }
    both("after an error", random_scene(2, 200, 500, 400, true), 500, 400, 3);
}

using Open = std::unique_ptr<Renderer> (*)(const std::string &);

// Renderers must not get in each other's way.
static void test_two(Open open, const std::string &name) {
    Scene scene = random_scene(7, 60, 300, 200, true);
    Image expected(300, 200);
    cpu_renderer()->render(scene, expected);
    auto a = open(name), b = open(name);
    for (int i = 0; i < 3; i++) {
        Image one(300, 200), two(300, 200);
        if (a) a->render(scene, one);
        b->render(scene, two);
        if (a) compare("first of two", expected.pixels, one.pixels, 3);
        compare(a ? "second of two" : "the one that is left", expected.pixels, two.pixels, 3);
        if (i == 1) a.reset();
    }
}

// A program may use OpenGL itself: its own context must stay the current one.
static void test_own_context(const std::string &name) {
    egl::Functions f;
    auto get = reinterpret_cast<egl::Function (*)(const char *)>(gpu::find_function("libEGL.so.1", "eglGetProcAddress"));
#define X(name, result, arguments) f.name = reinterpret_cast<result(*) arguments>(get("egl" #name));
    GESSO_EGL_FUNCTIONS(X)
#undef X
    egl::Handle devices[16], display = nullptr, context = nullptr;
    int count = 0;
    f.QueryDevicesEXT(16, devices, &count);
    unsigned api = f.QueryAPI(); // OpenGL ES, unless changed
    for (int i = 0; i < count && !context; i++) {
        display = f.GetPlatformDisplay(egl::PLATFORM_DEVICE_EXT, devices[i], nullptr);
        if (display && f.Initialize(display, nullptr, nullptr)) context = f.CreateContext(display, nullptr, nullptr, nullptr);
    }
    bool ok = context && f.MakeCurrent(display, nullptr, nullptr, context);
    {
        auto renderer = opengl_renderer(name);
        Image image(10, 10);
        renderer->render({}, image);
        ok = ok && f.GetCurrentContext() == context && f.GetCurrentDisplay() == display;
    }
    ok = ok && f.GetCurrentContext() == context && f.QueryAPI() == api;
    if (!ok) failures++;
    std::printf("  the context of the program %s\n", ok ? "stays" : "was lost: FAILED");
    if (!context) return;
    f.MakeCurrent(display, nullptr, nullptr, nullptr);
    f.DestroyContext(display, context);
}

static bool on_cpu(const std::string &name) {
    return name.find("llvmpipe") != name.npos || name == "Microsoft Basic Render Driver";
}

int main(int argc, char **argv) {
    struct Backend {
        std::string name;
        Open open;
        std::vector<std::string> (*devices)();
    };
    const Backend backends[] = {{"vulkan", vulkan_renderer, vulkan_devices},
                                {"opengl", opengl_renderer, opengl_devices},
                                {"direct3d", direct3d_renderer, direct3d_devices}};
    const Backend *backend = std::find_if(std::begin(backends), std::end(backends), [&](const Backend &b) { return argc > 1 && b.name == argv[1]; });
    if (backend == std::end(backends)) return std::fprintf(stderr, "which: vulkan, opengl or direct3d?\n"), 2;
#ifdef _WIN32
    Direct3DChecks checks;
#endif
    std::vector<std::string> names(argv + 2, argv + argc);
    if (names.empty())
        for (const std::string &name : backend->devices())
            if (!on_cpu(name)) names.push_back(name);
    if (names.empty()) std::printf("this machine has no GPU for %s: nothing tested\n", argv[1]);
    for (const std::string &name : names) {
        test(*backend->open(name));
        test_two(backend->open, name);
        if (backend->name == "opengl") test_own_context(name);
    }
#ifdef _WIN32
    if (backend->name == "direct3d") failures += checks.report();
#endif
    return failures != 0;
}

// Shows a scene in a window with every GPU, for tests/window/shared.sh, which then compares the
// screen with what the CPU draws.
//
// shared vulkan|opengl DIRECTORY    for the CPU, the GPU of the display, and then each GPU: writes expected.png there, prints how the frames
//                                   got to the display, and waits for a line
// shared compare A B [flipped]      whether the top left of B looks like A; or the bottom left, upside down
#include "gesso_window.h"
#include "window/base.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace gesso;

static Scene scene_at(int step, int width, int height, const Picture &picture) {
    Scene scene;
    float w = static_cast<float>(width), h = static_cast<float>(height), t = static_cast<float>(step);
    scene.fill(Path().rect({0, 0}, {w / 2, h / 2}), rgb(0xff0000));
    scene.fill(Path().rect({w / 2, h / 2}, {w / 2, h / 2}), LinearGradient{{w / 2, 0}, {w, 0}, {{0, rgb(0x336699)}, {1, rgb(0xffcc00)}}});
    scene.picture(picture, {w / 2 + t, 20}, {w / 3, h / 3});
    scene.fill(Path().circle({w / 4 + t * 3, h * 0.6f}, h / 5), rgb(0x00ff00, 0.5f));
    scene.blur_behind(Path().rounded_rect({w * 0.3f, h * 0.3f + t}, {w / 3, h / 2}, 20), 9); // which needs to read the frame
    return scene;
}

static int compare(const char *a, const char *b, bool flipped) {
    Image expected = Image::load(a), screen = Image::load(b);
    if (screen.width < expected.width || screen.height < expected.height) return std::printf("the screen is too small\n"), 1;
    int largest = 0, wrong = 0;
    for (int y = 0; y < expected.height; y++)
        for (int x = 0; x < expected.width; x++) {
            std::uint32_t p = expected.pixels[static_cast<std::size_t>(y * expected.width + x)], q = screen.pixels[static_cast<std::size_t>((flipped ? screen.height - 1 - y : y) * screen.width + x)];
            int most = 0;
            for (int shift : {0, 8, 16}) most = std::max(most, std::abs(static_cast<int>(p >> shift & 255) - static_cast<int>(q >> shift & 255)));
            largest = std::max(largest, most);
            wrong += most > 3;
        }
    std::printf("largest difference %d, %d pixels are wrong\n", largest, wrong);
    return wrong > 0;
}

int main(int argc, char **argv) {
    if (argc >= 4 && !std::strcmp(argv[1], "compare")) return compare(argv[2], argv[3], argc > 4);
    if (argc != 3) return 2;
    const bool vulkan = !std::strcmp(argv[1], "vulkan");
    const std::string expected = std::string(argv[2]) + "/expected.png";
    Image pattern(300, 200);
    for (int i = 0; i < 300 * 200; i++) pattern.pixels[static_cast<std::size_t>(i)] = to_pixel(rgb(static_cast<std::uint32_t>(i * 7919) & 0xffffff));
    const Picture picture(pattern);

    auto window = open_window({.title = "gesso shared", .width = 640, .height = 480});
    std::vector<std::string> devices = vulkan ? vulkan_devices() : opengl_devices();
    devices.insert(devices.begin(), {"CPU", "display"});
    if (const std::uint64_t number = window::display_device(*window); best_renderer(*window)->name() != window::vulkan_renderer_on(number)->name())
        return std::printf("best_renderer() takes another GPU than that of the display\n"), 1;
    for (const std::string &device : devices) {
        auto renderer = device == "CPU" ? cpu_renderer() : device == "display" ? (vulkan ? window::vulkan_renderer_on : window::opengl_renderer_on)(window::display_device(*window)) : vulkan ? vulkan_renderer(device) : opengl_renderer(device);
        double time = 0;
        int frames = 0;
        for (int step = 0; step < 60; step++) {
            if (!window->next_frame()) return 1;
            Scene scene = scene_at(step, window->frame().width, window->frame().height, picture);
            auto start = std::chrono::steady_clock::now();
            renderer->show(scene, rgb(0x204060), *window);
            if (step >= 10) time += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(), frames++;
        }
        if (!window->next_frame()) return 1; // the last one is on the screen now
        Image image(window->frame().width, window->frame().height, rgb(0x204060));
        cpu_renderer()->render(scene_at(59, image.width, image.height, picture), image);
        image.save_png(expected);
        std::printf("%s %dx%d %.2f ms %s\n", dynamic_cast<window::Base &>(*window).shares_frames() ? "shared" : "copied", image.width, image.height,
                    time / frames, device.c_str());
        std::fflush(stdout);
        if (std::getchar() == EOF) return 1;
    }
    std::printf("done\n");
}

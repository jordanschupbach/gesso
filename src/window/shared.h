// Frames that stay in the memory of the GPU.
//
// On Linux, a renderer draws into an image that the display server can use too, as a "dma-buf".
// That only works if both use the same GPU. On Windows, it gets a surface, which belongs to the
// system's own way of doing this. Otherwise frames go through main memory, with Window::present().
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace gesso {
class Renderer;
class Window;
}

namespace gesso::window {

// The bytes are those of B8G8R8A8, but the alpha is ignored.
struct SharedImage {
    struct Plane { // most images have one
        int file;
        std::uint32_t offset, stride;
    };
    int width = 0, height = 0;
    std::uint64_t modifier = 0; // how the GPU arranges the pixels, as a number of Linux
    std::vector<Plane> planes;
    std::uint64_t renderer = 0; // FrameSource::id of the one that made it

    SharedImage() = default;
    ~SharedImage(); // closes the files; the display server has its own
    SharedImage(const SharedImage &) = delete;
    SharedImage &operator=(const SharedImage &) = delete;
};

// The GPU of the display server, and the arrangements that it understands.
struct DisplayGpu {
    std::uint64_t device = 0; // the number of its file in /dev/dri
    std::vector<std::uint64_t> modifiers;
};

// What a renderer does for this.
class FrameSource {
public:
    virtual ~FrameSource() = default;
    virtual std::uint64_t id() const = 0; // another one for each renderer
    virtual bool uses(std::uint64_t device) const = 0;
    // A new image with one of the arrangements, or null. The renderer frees its side of it once
    // nobody else has the pointer.
    virtual std::shared_ptr<SharedImage> create(int width, int height, const std::vector<std::uint64_t> &modifiers) = 0;
    // Draws the frame, and waits until the GPU is done.
    virtual void draw(const SharedImage &image) = 0;
};

// Shows a frame that way. If that is not possible, it returns false and nothing has happened.
bool present_shared(Window &window, FrameSource &source);

// A part of a window that only one renderer shows its frames in. It is gone once the window has
// no pointer to it any more.
struct Surface {
    void *window; // a HWND
};
using ShowOn = std::function<bool(const std::shared_ptr<Surface> &surface, int width, int height)>;
// The same with a surface, for the renderer with this number. Show returns false if it cannot.
bool present_on_surface(Window &window, std::uint64_t renderer, const ShowOn &show);

// The GPU that the window is shown with, as a number of a file in /dev/dri; 0 if that is unknown.
std::uint64_t display_device(Window &window);

std::uint64_t new_source_id();
std::uint64_t device_number(const char *file);                // 0 if there is no such file
std::uint64_t device_number(std::uint64_t major, std::uint64_t minor);
void wait_until_unused(const SharedImage &image);             // by GPUs, for at most a second

// Renderers on this GPU, or std::runtime_error.
std::unique_ptr<Renderer> vulkan_renderer_on(std::uint64_t device);
std::unique_ptr<Renderer> opengl_renderer_on(std::uint64_t device);

} // namespace gesso::window

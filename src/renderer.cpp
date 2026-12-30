#include "gesso_window.h"
#include "window/shared.h"
#include <cstdlib>
#include <stdexcept>

namespace gesso {

std::unique_ptr<Renderer> best_renderer() {
    const char *variable = std::getenv("GESSO_RENDERER");
    std::string wish = variable ? variable : "";
    std::size_t colon = wish.find(':');
    std::string backend = wish.substr(0, colon), device = colon == wish.npos ? "" : wish.substr(colon + 1);
    if (backend == "cpu") return cpu_renderer();
    if (backend == "vulkan") return vulkan_renderer(device);
    if (backend == "opengl") return opengl_renderer(device);
    if (backend == "direct3d") return direct3d_renderer(device);
    if (!backend.empty()) throw std::runtime_error("GESSO_RENDERER must be cpu, vulkan, opengl or direct3d; all but the first also with :DEVICE");
    for (auto *open : {direct3d_renderer, vulkan_renderer, opengl_renderer}) {
        try {
            return open("");
        } catch (const std::runtime_error &) { // the next one
        }
    }
    return cpu_renderer();
}

std::unique_ptr<Renderer> best_renderer(Window &window) {
    const char *wish = std::getenv("GESSO_RENDERER");
    // On Windows, the first GPU is the one with the main screen anyway.
    if (std::uint64_t device = wish && *wish ? 0 : window::display_device(window))
        for (auto *open : {window::vulkan_renderer_on, window::opengl_renderer_on}) {
            try {
                return open(device);
            } catch (const std::runtime_error &) { // the next one
            }
        }
    return best_renderer();
}

} // namespace gesso

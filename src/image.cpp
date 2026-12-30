#include "file.h"
#include "formats.h"
#include "gesso.h"
#include <stdexcept>
#include "pixels.h"

namespace gesso {

std::uint32_t to_pixel(Color c) {
    auto unit = [](float v) { return v > 0 ? (v < 1 ? v : 1.0f) : 0.0f; }; // NaN becomes 0
    float a = unit(c.a);
    auto byte = [](float v) { return static_cast<std::uint32_t>(v * 255 + 0.5f); };
    return byte(unit(c.r) * a) | byte(unit(c.g) * a) << 8 | byte(unit(c.b) * a) << 16 | byte(a) << 24;
}

Image::Image(int width, int height, Color background)
    : width(width), height(height),
      pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), to_pixel(background)) {}

void Image::clear(Color color) { fill(pixels.data(), static_cast<int>(pixels.size()), to_pixel(color)); }

Image Image::decode(const std::vector<std::uint8_t> &file) {
    if (is_png(file)) return decode_png(file);
    if (is_jpeg(file)) return decode_jpeg(file);
    throw std::runtime_error("this is neither a PNG nor a JPEG file");
}

Image Image::load(const std::string &file) {
    std::vector<std::uint8_t> bytes = read_file(file);
    try {
        return decode(bytes);
    } catch (const std::runtime_error &e) {
        throw std::runtime_error(file + ": " + e.what());
    }
}

} // namespace gesso

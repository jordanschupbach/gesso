// Paints, prepared for every backend.
#pragma once
#include "gesso.h"
#include <array>

namespace gesso {

// The colors of a gradient from 0 to 1, as pixels.
class Ramp {
public:
    static constexpr int size = 1024;
    explicit Ramp(const std::vector<Stop> &stops);
    std::uint32_t operator()(float t) const {
        if (!(t > 0)) return colors_.front();
        if (t >= 1) return colors_.back();
        return colors_[static_cast<std::size_t>(t * static_cast<float>(size - 1) + 0.5f)];
    }
    const std::array<std::uint32_t, size> &colors() const { return colors_; }
    bool opaque() const { return opaque_; }

private:
    std::array<std::uint32_t, size> colors_;
    bool opaque_ = true;
};

// How to color the pixel (x, y), both counted from 0. For gradients, map takes it
// to the place in the ramp: the x of the result if the gradient is linear, or
// the distance of the result from (0, 0) if it is radial. For pictures, map takes it to
// the place in the image, where (0, 0) is the center of its first pixel.
struct Shading {
    enum class Kind { solid, linear, radial, picture };
    Kind kind;
    std::uint32_t color = 0; // if solid
    Affine map = {};
    const std::vector<Stop> *stops = nullptr; // of the draw
    const Image *image = nullptr;             // the level of the picture that fits best
    std::uint64_t image_id = 0;               // a number for it that no other image ever has
    unsigned alpha = 255;                     // of the picture as a whole
    bool opaque = false;                      // whether the picture is, without that alpha
};
Shading shade(const Scene::Draw &draw); // its transform must have an inverse

} // namespace gesso

// Reads the pixels of a picture that is moved, scaled or turned. The shaders do the same.
#pragma once
#include "gesso.h"
#include "pixels.h"
#include <algorithm>
#include <cstring>

namespace gesso::cpu {

class Sampler {
public:
    // Map takes a pixel of the canvas to its place in the image, where (0, 0) is the center of
    // the first pixel. It must be as Shading::map.
    Sampler(const Image &image, const Affine &map) : image_(image), map_(map), step_x_(fixed(map.a)), step_y_(fixed(map.b)) {}

    // The n pixels that begin at (x, y).
    void read(int x, int y, int n, std::uint32_t *to) const {
        const double px = x, py = y;
        std::int64_t at_x = fixed(px * map_.a + py * map_.c + map_.e) + half, at_y = fixed(px * map_.b + py * map_.d + map_.f) + half;
        if (step_y_) {
            const auto columns = static_cast<std::uint64_t>(image_.width - 1), rows = static_cast<std::uint64_t>(image_.height - 1);
            for (int i = 0; i < n; i++, at_x += step_x_, at_y += step_y_) {
                auto left = static_cast<std::uint64_t>(at_x >> 32), top = static_cast<std::uint64_t>(at_y >> 32); // huge if negative
                if (left < columns && top < rows) {
                    const std::uint32_t *a = image_.pixels.data() + top * (columns + 1) + left;
                    to[i] = mix(a, a + 1, a + columns + 1, a + columns + 2, part(at_x), part(at_y));
                    continue;
                }
                Row row(image_, at_y);
                to[i] = row.at(column(at_x), column(at_x + one), part(at_x));
            }
            return;
        }
        Row row(image_, at_y);
        // What is left and right of the image, or at its sides, needs a closer look.
        int i = 0;
        for (; i < n && at_x < 0; i++, at_x += step_x_) to[i] = row.at(column(at_x), column(at_x + one), part(at_x));
        const std::int64_t end = (static_cast<std::int64_t>(image_.width) - 1) << 32;
        if (step_x_ == one && part(at_x) == 0 && row.t == 0) { // as large as it is
            int whole = static_cast<int>(std::clamp<std::int64_t>(image_.width - (at_x >> 32), 0, n - i));
            if (whole) std::memcpy(to + i, row.a + (at_x >> 32), static_cast<std::size_t>(whole) * sizeof *to);
            i += whole, at_x += whole * one;
        } else
            for (; i < n && at_x < end && at_x >= 0; i++, at_x += step_x_) to[i] = row.at(at_x >> 32, (at_x >> 32) + 1, part(at_x));
        for (; i < n; i++, at_x += step_x_) to[i] = row.at(column(at_x), column(at_x + one), part(at_x));
    }

private:
    // Places are counted in 1 / 2^32 of a pixel, and then rounded to 1 / 256.
    static constexpr std::int64_t one = std::int64_t{1} << 32, half = one / 512;
    static std::int64_t fixed(double v) { return static_cast<std::int64_t>(v * 4294967296.0); }
    static unsigned part(std::int64_t at) { return static_cast<unsigned>(at >> 24 & 255); }
    std::ptrdiff_t column(std::int64_t at) const { return std::clamp<std::int64_t>(at >> 32, 0, image_.width - 1); }

    // Between four pixels, s / 256 from left to right and t / 256 from a to b.
    static std::uint32_t mix(const std::uint32_t *a, const std::uint32_t *a_right, const std::uint32_t *b, const std::uint32_t *b_right, unsigned s, unsigned t) {
        unsigned both = (s * t + 128) >> 8;
        return join(spread(*a) * (256 - s - t + both) + spread(*a_right) * (s - both) + spread(*b) * (t - both) + spread(*b_right) * both);
    }

    struct Row { // two of them, and how far it is from the first to the second
        const std::uint32_t *a, *b;
        unsigned t;
        Row(const Image &image, std::int64_t at) : t(part(at)) {
            auto start = [&](std::int64_t y) { return image.pixels.data() + std::clamp<std::int64_t>(y, 0, image.height - 1) * image.width; };
            a = start(at >> 32), b = start((at >> 32) + 1);
        }
        std::uint32_t at(std::ptrdiff_t left, std::ptrdiff_t right, unsigned s) const {
            return mix(a + left, a + right, b + left, b + right, s, t);
        }
    };

    const Image &image_;
    Affine map_;
    std::int64_t step_x_, step_y_;
};

} // namespace gesso::cpu

#include "cpu/blur.h"
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace gesso::cpu {
namespace {

// Sums of pixels times weights up to 65536 in all, or of up to 65536 pixels: 32 bits for each channel.
struct Colors {
    static constexpr std::size_t size = 2; // how many numbers it takes
    static constexpr std::uint64_t low = 0x000000ff000000ffu;
    static void add(std::uint64_t *sum, std::uint32_t pixel, std::uint32_t weight) {
        const std::uint64_t both = pixel | static_cast<std::uint64_t>(pixel) << 16;
        sum[0] += (both & low) * weight;
        sum[1] += (both >> 8 & low) * weight;
    }
    static void add(std::uint64_t *sum, std::uint32_t a, std::uint32_t b, std::uint32_t weight) { // both with that weight
        const std::uint64_t one = a | static_cast<std::uint64_t>(a) << 16, two = b | static_cast<std::uint64_t>(b) << 16;
        sum[0] += ((one & low) + (two & low)) * weight;
        sum[1] += ((one >> 8 & low) + (two >> 8 & low)) * weight;
    }
    // Each channel / 65536, rounded.
    static std::uint32_t finish(const std::uint64_t *sum) {
        const std::uint64_t half = 0x0000800000008000u;
        const std::uint64_t a = (sum[0] + half) >> 16 & low, b = (sum[1] + half) >> 16 & low;
        return static_cast<std::uint32_t>(a | a >> 16 | b << 8 | b >> 8);
    }
    static std::uint32_t divide(const std::uint64_t *sum, std::uint64_t n) {
        const std::uint64_t half = n / 2, mask = 0xffffffffu;
        return static_cast<std::uint32_t>(((sum[0] & mask) + half) / n | ((sum[0] >> 32) + half) / n << 16 | ((sum[1] & mask) + half) / n << 8 |
                                          ((sum[1] >> 32) + half) / n << 24);
    }
};
struct Alpha {
    static constexpr std::size_t size = 1;
    static void add(std::uint64_t *sum, std::uint32_t pixel, std::uint32_t weight) { *sum += static_cast<std::uint64_t>(pixel >> 24) * weight; }
    static void add(std::uint64_t *sum, std::uint32_t a, std::uint32_t b, std::uint32_t weight) {
        *sum += static_cast<std::uint64_t>((a >> 24) + (b >> 24)) * weight;
    }
    static std::uint32_t finish(const std::uint64_t *sum) { return static_cast<std::uint32_t>((*sum + 32768) >> 16) << 24; }
    static std::uint32_t divide(const std::uint64_t *sum, std::uint64_t n) { return static_cast<std::uint32_t>((*sum + n / 2) / n) << 24; }
};

std::size_t count(const Area &a) { return static_cast<std::size_t>(a.width()) * static_cast<std::size_t>(a.height()); }

} // namespace

template <class Sum>
void Blurrer::make_smaller(const std::uint32_t *pixels, std::ptrdiff_t stride, const Area &around, const Area &drawn, int factor, const BlurSteps &steps) {
    const Area &small = steps.small;
    small_.resize(count(small));
    const auto columns = static_cast<std::size_t>(small.width());
    std::uint32_t *to = small_.data();
    for (int row = small.top; row < small.bottom; row++, to += columns) {
        sums_.assign(columns * Sum::size, 0);
        const int top = std::max(row * factor, drawn.top), bottom = std::min((row + 1) * factor, drawn.bottom);
        for (int y = top; y < bottom; y++) {
            const std::uint32_t *from = pixels + (y - around.top) * stride - around.left;
            std::uint64_t *sum = sums_.data();
            for (int column = small.left; column < small.right; column++, sum += Sum::size) {
                const int end = std::min((column + 1) * factor, drawn.right);
                for (int x = std::max(column * factor, drawn.left); x < end; x++) Sum::add(sum, from[x], 1);
            }
        }
        for (std::size_t i = 0; i < columns; i++) {
            int n = factor * factor;
            if (steps.only_inside) {
                const int left = (small.left + static_cast<int>(i)) * factor;
                n = (bottom - top) * (std::min(left + factor, drawn.right) - std::max(left, drawn.left));
            }
            to[i] = Sum::divide(&sums_[i * Sum::size], static_cast<std::uint64_t>(n));
        }
    }
}

template <class Sum> void Blurrer::filter(const std::uint32_t *from, std::ptrdiff_t stride, const Blur &blur, const BlurSteps &steps) {
    const int r = blur.radius;
    const Area &small = steps.small, &across = steps.across, &result = steps.result;
    weights_.resize(static_cast<std::size_t>(2 * r + 1));
    double all = 0;
    auto weight = [&](int i) { return std::exp(-i * i / (2 * static_cast<double>(blur.sigma) * static_cast<double>(blur.sigma))); };
    for (int i = -r; i <= r; i++) all += weight(i);
    std::uint32_t rest = 65536;
    for (int i = -r; i <= r; i++) rest -= weights_[static_cast<std::size_t>(i + r)] = static_cast<std::uint32_t>(weight(i) / all * 65536 + 0.5);
    weights_[static_cast<std::size_t>(r)] += rest;
    const std::uint32_t *weights = weights_.data() + r;
    // For a sum of the weights from first to last.
    auto finish = [&](const std::uint64_t *sum, int first, int last) {
        if (!steps.only_inside || (first == -r && last == r)) return Sum::finish(sum);
        std::uint64_t used = 0;
        for (int i = first; i <= last; i++) used += weights[i];
        return used ? Sum::divide(sum, used) : 0u;
    };

    const int columns = result.width();
    across_.resize(count(across));
    std::uint32_t *to = across_.data();
    for (int y = across.top; y < across.bottom; y++, to += columns) {
        const std::uint32_t *row = from + (y - small.top) * stride - small.left;
        for (int x = result.left; x < result.right; x++) {
            std::uint64_t sum[Sum::size] = {};
            if (x - r >= small.left && x + r < small.right) {
                Sum::add(sum, row[x], weights[0]);
                for (int i = 1; i <= r; i++) Sum::add(sum, row[x - i], row[x + i], weights[i]);
                to[x - result.left] = Sum::finish(sum);
            } else {
                const int first = std::max(-r, small.left - x), last = std::min(r, small.right - 1 - x);
                for (int i = first; i <= last; i++) Sum::add(sum, row[x + i], weights[i]);
                to[x - result.left] = finish(sum, first, last);
            }
        }
    }
    for (int y = result.top; y < result.bottom; y++) {
        sums_.assign(static_cast<std::size_t>(columns) * Sum::size, 0);
        auto row = [&](int i) { return y + i >= across.top && y + i < across.bottom ? across_.data() + static_cast<std::ptrdiff_t>(y + i - across.top) * columns : nullptr; };
        for (int i = 0; i <= r; i++) {
            const std::uint32_t *a = row(-i), *b = i ? row(i) : nullptr;
            std::uint64_t *sum = sums_.data();
            if (a && b) {
                for (int x = 0; x < columns; x++, sum += Sum::size) Sum::add(sum, a[x], b[x], weights[i]);
            } else if (a || b) {
                if (!a) a = b;
                for (int x = 0; x < columns; x++, sum += Sum::size) Sum::add(sum, a[x], weights[i]);
            }
        }
        std::uint32_t *line = result_.pixels.data() + static_cast<std::ptrdiff_t>(y - result.top) * columns;
        const int first = std::max(-r, across.top - y), last = std::min(r, across.bottom - 1 - y);
        if (steps.only_inside && (first > -r || last < r))
            for (int x = 0; x < columns; x++) line[x] = finish(&sums_[static_cast<std::size_t>(x) * Sum::size], first, last);
        else
            for (int x = 0; x < columns; x++) line[x] = Sum::finish(&sums_[static_cast<std::size_t>(x) * Sum::size]);
    }
}

const Image &Blurrer::run(const std::uint32_t *pixels, const Area &around, const Area &drawn, const Blur &blur, const BlurSteps &steps,
                          bool only_alpha) {
    const Area &small = steps.small, &result = steps.result;
    result_.width = result.width(), result_.height = result.height();
    result_.pixels.resize(count(result));
    if (blur.radius == 0) {
        std::fill(result_.pixels.begin(), result_.pixels.end(), 0u);
        const Area both = intersect(small, result);
        for (int y = both.top; y < both.bottom && both.left < both.right; y++) {
            const std::uint32_t *from = pixels + static_cast<std::ptrdiff_t>(y - around.top) * around.width() - around.left;
            std::copy(from + both.left, from + both.right, result_.pixels.begin() + static_cast<std::ptrdiff_t>(y - result.top) * result.width() + both.left - result.left);
        }
        return result_;
    }
    std::ptrdiff_t stride = around.width();
    const std::uint32_t *from = pixels + (small.top - around.top) * stride + small.left - around.left;
    if (blur.factor > 1) {
        if (only_alpha) make_smaller<Alpha>(pixels, stride, around, drawn, blur.factor, steps);
        else make_smaller<Colors>(pixels, stride, around, drawn, blur.factor, steps);
        from = small_.data(), stride = small.width();
    }
    if (only_alpha) filter<Alpha>(from, stride, blur, steps);
    else filter<Colors>(from, stride, blur, steps);
    return result_;
}

} // namespace gesso::cpu

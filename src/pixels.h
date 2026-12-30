// Arithmetic on pixels: several channels at once within ordinary integers, since
// r++ does not have vector types.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace gesso {

// Multiplies each byte by a / 255, rounded to nearest: one pixel in 32 bits or two in 64.
template <class T> T scale(T pixels, unsigned a) {
    constexpr T low = static_cast<T>(0x00ff00ff00ff00ffu), half = static_cast<T>(0x0080008000800080u);
    T even = (pixels & low) * a + half, odd = (pixels >> 8 & low) * a + half;
    even = (even + (even >> 8 & low)) >> 8 & low;
    odd = (odd + (odd >> 8 & low)) & static_cast<T>(~low);
    return even | odd;
}

// Several pixels at once in the proportions of the weights, whose sum is 256: add up
// spread(pixel) * weight, then join().
inline std::uint64_t spread(std::uint32_t pixel) { return (pixel | std::uint64_t{pixel} << 24) & 0x00ff00ff00ff00ffu; }
inline std::uint32_t join(std::uint64_t sum) {
    sum = (sum + 0x0080008000800080u) >> 8 & 0x00ff00ff00ff00ffu;
    return static_cast<std::uint32_t>(sum | sum >> 24);
}

// Copies ever larger parts of the pixels that are already there, because memcpy
// is much faster than a loop that r++ compiles.
inline void fill(std::uint32_t *to, int n, std::uint32_t color) {
    int done = std::min(n, 16);
    for (int i = 0; i < done; i++) to[i] = color;
    for (; done < n; done *= 2)
        std::memcpy(to + done, to, static_cast<std::size_t>(std::min(done, n - done)) * sizeof *to);
}

// Draws the color over the pixels.
inline void blend(std::uint32_t *to, int n, std::uint32_t color) {
    unsigned rest = 255 - (color >> 24);
    if (rest == 0) return fill(to, n, color);
    std::uint64_t colors = std::uint64_t{color} << 32 | color, two;
    int i = 0;
    for (; i + 2 <= n; i += 2) {
        std::memcpy(&two, to + i, sizeof two);
        two = colors + scale(two, rest);
        std::memcpy(to + i, &two, sizeof two);
    }
    if (i < n) to[i] = color + scale(to[i], rest);
}

// Draws pixels over others, with this alpha.
inline void blend(std::uint32_t *to, const std::uint32_t *from, int n, unsigned alpha) {
    std::uint64_t source, two;
    int i = 0;
    for (; i + 2 <= n; i += 2) {
        std::memcpy(&source, from + i, sizeof source);
        if (!source) continue;
        if (alpha != 255) source = scale(source, alpha);
        const auto first = static_cast<unsigned>(source >> 24 & 255), second = static_cast<unsigned>(source >> 56);
        if ((first & second) != 255) {
            std::memcpy(&two, to + i, sizeof two);
            if (first == second) source += scale(two, 255 - first);
            else source += scale(two & 0xffffffffu, 255 - first) | scale(two >> 32, 255 - second) << 32;
        }
        std::memcpy(to + i, &source, sizeof source);
    }
    if (i < n) {
        const std::uint32_t last = scale(from[i], alpha);
        to[i] = last + scale(to[i], 255 - (last >> 24));
    }
}

// Puts pixels in the place of others, as far as this alpha goes.
inline void replace(std::uint32_t *to, const std::uint32_t *from, int n, unsigned alpha) {
    if (alpha == 255) {
        std::memcpy(to, from, static_cast<std::size_t>(n) * sizeof *to);
        return;
    }
    for (int i = 0; i < n; i++) to[i] = scale(from[i], alpha) + scale(to[i], 255 - alpha);
}

// Copies pixels while exchanging red and blue, the order that displays use.
inline void copy_swapped(std::uint32_t *to, const std::uint32_t *from, int n) {
    std::uint64_t two;
    int i = 0;
    for (; i + 2 <= n; i += 2) {
        std::memcpy(&two, from + i, sizeof two);
        two = (two & 0xff00ff00ff00ff00u) | (two & 0x000000ff000000ffu) << 16 | (two >> 16 & 0x000000ff000000ffu);
        std::memcpy(to + i, &two, sizeof two);
    }
    if (i < n) to[i] = (from[i] & 0xff00ff00u) | (from[i] & 255) << 16 | (from[i] >> 16 & 255);
}

} // namespace gesso

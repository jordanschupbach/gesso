// What the memory of this machine allows: the ceiling for anything that writes
// a whole 1920x1080 frame of 32-bit pixels.
#include "bench.h"
#include "pixels.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

static constexpr std::size_t pixels = 1920 * 1080;

BENCH(frame_fill_loop) {
    std::vector<std::uint32_t> frame(pixels);
    std::uint32_t color = 0xff000000;
    b.items(pixels);
    while (b.next()) {
        std::fill(frame.begin(), frame.end(), color++);
        bench::keep(frame.data());
    }
}

BENCH(frame_memset) {
    std::vector<std::uint32_t> frame(pixels);
    b.items(pixels);
    while (b.next()) {
        std::memset(frame.data(), 0xff, pixels * sizeof frame[0]);
        bench::keep(frame.data());
    }
}

BENCH(frame_memcpy) {
    std::vector<std::uint32_t> from(pixels, 0xff336699), to(pixels);
    b.items(pixels);
    while (b.next()) {
        std::memcpy(to.data(), from.data(), pixels * sizeof to[0]);
        bench::keep(to.data());
    }
}

// What it costs to show a frame in a window.
BENCH(frame_copy_swapped) {
    std::vector<std::uint32_t> from(pixels, 0xff336699), to(pixels);
    b.items(pixels);
    while (b.next()) {
        gesso::copy_swapped(to.data(), from.data(), static_cast<int>(pixels));
        bench::keep(to.data());
    }
}

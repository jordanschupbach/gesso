// Reading font files, whose numbers are big-endian. Files can be damaged: what is
// outside the data reads as 0, and a part that does not fit is cut off.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace gesso::font {

struct Bytes {
    const std::uint8_t *data = nullptr;
    std::size_t size = 0;

    explicit operator bool() const { return size != 0; }
    Bytes from(std::size_t at) const { return at < size ? Bytes{data + at, size - at} : Bytes{}; }
    Bytes part(std::size_t at, std::size_t length) const {
        Bytes b = from(at);
        return {b.data, std::min(b.size, length)};
    }
    std::uint32_t number(std::size_t at, std::size_t bytes) const {
        if (at > size || size - at < bytes) return 0;
        std::uint32_t v = 0;
        for (std::size_t i = 0; i < bytes; i++) v = v << 8 | data[at + i];
        return v;
    }
    int u8(std::size_t at) const { return at < size ? data[at] : 0; }
    int i8(std::size_t at) const { return static_cast<std::int8_t>(u8(at)); }
    int u16(std::size_t at) const { return static_cast<int>(number(at, 2)); }
    int i16(std::size_t at) const { return static_cast<std::int16_t>(number(at, 2)); }
    std::uint32_t u32(std::size_t at) const { return number(at, 4); }
    // The part that a 16-bit offset at this place leads to, or nothing if it is 0.
    Bytes follow(std::size_t at) const {
        int offset = u16(at);
        return offset ? from(static_cast<std::size_t>(offset)) : Bytes{};
    }
};

// The index in 0..n-1 whose key(i) is the wanted one, or -1; the keys ascend.
template <class Key> int search(int n, std::uint32_t wanted, Key key) {
    int low = 0, high = n - 1;
    while (low <= high) {
        int middle = (low + high) / 2;
        std::uint32_t k = key(middle);
        if (k == wanted) return middle;
        if (k < wanted) low = middle + 1;
        else high = middle - 1;
    }
    return -1;
}

} // namespace gesso::font

#include "inflate.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>

namespace gesso {
namespace {

[[noreturn]] void damaged() { throw std::runtime_error("the compressed data is damaged"); }

// Bits from the lowest to the highest of each byte.
class Bits {
public:
    Bits(const std::uint8_t *data, std::size_t length) : at_(data), end_(data + length) {}

    void fill() { // at least 57 bits, unless the data ends
        while (count_ <= 56 && at_ < end_) buffer_ |= std::uint64_t{*at_++} << count_, count_ += 8;
    }
    // Without a check, these need fill() before; missing bits are 0.
    std::uint32_t peek(int n) const { return static_cast<std::uint32_t>(buffer_ & ((std::uint64_t{1} << n) - 1)); }
    void skip(int n) {
        if (n > count_) damaged();
        buffer_ >>= n;
        count_ -= n;
    }
    std::uint32_t take(int n) {
        std::uint32_t v = peek(n);
        skip(n);
        return v;
    }
    std::uint32_t read(int n) { return fill(), take(n); }

    // The next n bytes as they are.
    const std::uint8_t *bytes(std::size_t n) {
        at_ -= count_ / 8;
        buffer_ = 0;
        count_ = 0;
        if (n > static_cast<std::size_t>(end_ - at_)) damaged();
        at_ += n;
        return at_ - n;
    }

private:
    const std::uint8_t *at_, *end_;
    std::uint64_t buffer_ = 0;
    int count_ = 0;
};

// A Huffman code, given by how many bits each symbol has.
class Code {
public:
    Code(const std::uint8_t *lengths, std::size_t n) {
        for (std::size_t i = 0; i < n; i++) count_[lengths[i]]++;
        count_[0] = 0;
        std::array<int, 16> next{}, code{}; // for each length, the next place in symbols_ and the next code
        for (std::size_t bits = 1; bits < 16; bits++) {
            next[bits] = next[bits - 1] + count_[bits - 1];
            code[bits] = (code[bits - 1] + count_[bits - 1]) << 1;
            if (code[bits] + count_[bits] > 1 << bits) damaged();
        }
        for (std::size_t i = 0; i < n; i++) {
            int bits = lengths[i];
            if (!bits) continue;
            auto b = static_cast<std::size_t>(bits);
            symbols_[static_cast<std::size_t>(next[b]++)] = static_cast<std::uint16_t>(i);
            unsigned v = static_cast<unsigned>(code[b]++), turned = 0; // the highest bit comes first
            for (int k = 0; k < bits; k++) turned |= (v >> k & 1) << (bits - 1 - k);
            for (; bits <= fast_bits && turned < fast_.size(); turned += 1u << bits)
                fast_[turned] = static_cast<std::uint16_t>(i << 4 | b);
        }
    }

    std::uint32_t read(Bits &bits) const { // needs 15 bits
        std::uint32_t entry = fast_[bits.peek(fast_bits)];
        if (entry) return bits.skip(static_cast<int>(entry & 15)), entry >> 4;
        int code = 0, first = 0, index = 0;
        std::uint32_t next = bits.peek(15);
        for (int n = 1; n < 16; n++, next >>= 1) {
            int count = count_[static_cast<std::size_t>(n)];
            code = code << 1 | static_cast<int>(next & 1);
            first <<= 1;
            if (code - first < count) return bits.skip(n), symbols_[static_cast<std::size_t>(index + code - first)];
            index += count;
            first += count;
        }
        damaged();
    }

private:
    static constexpr int fast_bits = 10;
    std::array<std::uint16_t, 1 << fast_bits> fast_{}; // symbol * 16 + bits, by the next bits; 0 if it has more
    std::array<int, 16> count_{};                      // of the symbols with this many bits
    std::array<std::uint16_t, 288> symbols_{};         // ordered by their codes
};

struct Codes {
    Code symbols, distances;
};

Codes read_codes(Bits &bits) {
    std::size_t symbols = bits.read(5) + 257, distances = bits.read(5) + 1, n = bits.read(4) + 4;
    if (symbols > 286 || distances > 30) damaged();
    constexpr std::uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    std::uint8_t lengths[19] = {}, all[286 + 30] = {};
    for (std::size_t i = 0; i < n; i++) lengths[order[i]] = static_cast<std::uint8_t>(bits.read(3));
    Code code(lengths, 19);
    for (std::size_t i = 0; i < symbols + distances;) {
        bits.fill();
        std::uint32_t v = code.read(bits);
        if (v < 16) {
            all[i++] = static_cast<std::uint8_t>(v);
            continue;
        }
        if (v == 16 && i == 0) damaged();
        std::uint8_t repeated = v == 16 ? all[i - 1] : std::uint8_t{0};
        std::size_t times = v == 16 ? 3 + bits.take(2) : v == 17 ? 3 + bits.take(3) : 11 + bits.take(7);
        if (times > symbols + distances - i) damaged();
        while (times--) all[i++] = repeated;
    }
    return {Code(all, symbols), Code(all + symbols, distances)};
}

const Codes &fixed_codes() {
    static const Codes codes = [] {
        std::uint8_t symbols[288], distances[30];
        for (int i = 0; i < 288; i++) symbols[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        std::fill(std::begin(distances), std::end(distances), std::uint8_t{5});
        return Codes{Code(symbols, 288), Code(distances, 30)};
    }();
    return codes;
}

} // namespace

std::vector<std::uint8_t> inflate(const std::uint8_t *data, std::size_t length, std::size_t size) {
    // The smallest value of each symbol for a length or distance, and how many bits add to it.
    constexpr std::uint16_t lengths[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    constexpr std::uint8_t length_bits[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    constexpr std::uint16_t distances[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    constexpr std::uint8_t distance_bits[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

    if (size / 1032 > length) damaged(); // it cannot be packed better, so this is not worth the memory
    std::vector<std::uint8_t> out(size);
    std::uint8_t *to = out.data(), *const begin = to, *const end = to + size;
    Bits bits(data, length);
    for (bool last = false; to < end;) {
        if (last) damaged();
        last = bits.read(1);
        std::uint32_t kind = bits.take(2);
        if (kind == 3) damaged();
        if (kind == 0) {
            const std::uint8_t *head = bits.bytes(4);
            std::size_t n = head[0] | static_cast<std::size_t>(head[1]) << 8;
            if ((n ^ 0xffff) != (head[2] | static_cast<std::size_t>(head[3]) << 8)) damaged();
            const std::uint8_t *from = bits.bytes(n);
            n = std::min(n, static_cast<std::size_t>(end - to));
            if (n) std::memcpy(to, from, n);
            to += n;
            continue;
        }
        const Codes codes = kind == 1 ? fixed_codes() : read_codes(bits);
        while (to < end) {
            bits.fill(); // enough for all of the following
            std::uint32_t symbol = codes.symbols.read(bits);
            if (symbol < 256) {
                *to++ = static_cast<std::uint8_t>(symbol);
                continue;
            }
            if (symbol == 256) break;
            if ((symbol -= 257) >= 29) damaged();
            std::size_t n = lengths[symbol] + bits.take(length_bits[symbol]);
            std::uint32_t far = codes.distances.read(bits);
            if (far >= 30) damaged();
            std::size_t distance = distances[far] + bits.take(distance_bits[far]);
            if (distance > static_cast<std::size_t>(to - begin)) damaged();
            n = std::min(n, static_cast<std::size_t>(end - to));
            if (distance >= n) std::memcpy(to, to - distance, n);
            else for (std::size_t i = 0; i < n; i++) to[i] = to[i - distance]; // repeats what it writes
            to += n;
        }
    }
    return out;
}

} // namespace gesso

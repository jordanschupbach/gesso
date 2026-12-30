// Reads JPEG files: the usual ones with 8 bits, also progressive ones. Where the standard leaves
// a choice, such as how colors of a lower resolution are enlarged, the result is exactly that of
// libjpeg, which most programs use. `make test-jpeg` compares the two.
#include "formats.h"
#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace gesso {

namespace {

[[noreturn]] void damaged() { throw std::runtime_error("the JPEG file is damaged"); }
[[noreturn]] void unsupported(const char *what) { throw std::runtime_error(std::string("JPEG files with ") + what + " are not supported"); }

// The order in which the 64 coefficients of a block are stored.
constexpr std::uint8_t zigzag[64] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

// Codes of up to 16 bits, each for one byte.
class Codes {
public:
    // How many there are of each length, and then their values.
    Codes(const std::uint8_t *counts, const std::uint8_t *values) {
        unsigned code = 0, index = 0;
        for (unsigned length = 1; length <= 16; length++, code <<= 1) {
            first_[length] = static_cast<int>(index) - static_cast<int>(code);
            for (unsigned i = 0; i < counts[length - 1]; i++, code++, index++) {
                if (code >> length) damaged();
                values_[index] = values[index];
                if (length > quick_bits) continue;
                for (unsigned rest = 0; rest < 1u << (quick_bits - length); rest++)
                    quick_[code << (quick_bits - length) | rest] = static_cast<std::uint16_t>(length << 8 | values[index]);
            }
            end_[length] = code << (16 - length);
        }
    }
    // The code at the start of these 16 bits: its value + 256 * its length.
    unsigned find(unsigned bits) const {
        if (unsigned found = quick_[bits >> (16 - quick_bits)]) return found;
        for (unsigned length = quick_bits + 1; length <= 16; length++)
            if (bits < end_[length]) return values_[static_cast<std::size_t>(first_[length] + static_cast<int>(bits >> (16 - length))) & 255] | length << 8;
        damaged();
    }

private:
    static constexpr unsigned quick_bits = 9;
    std::array<std::uint16_t, 1 << quick_bits> quick_{};
    std::array<std::uint8_t, 256> values_{};
    int first_[17] = {};      // for each length, what to add to a code to get the index of its value
    unsigned end_[17] = {};   // the first 16 bits that are too large for this length
};

// The bits of a scan. They end at the next marker, which is a byte 255 and then another one that
// is not 0.
class Bits {
public:
    Bits(const std::uint8_t *at, const std::uint8_t *end) : at_(at), end_(end) {}

    unsigned code(const Codes &codes) {
        fill();
        unsigned found = codes.find(static_cast<unsigned>(bits_ >> 48));
        skip(found >> 8);
        return found & 255;
    }
    unsigned get(unsigned count) { // at most 16
        if (!count) return 0;
        fill();
        auto v = static_cast<unsigned>(bits_ >> (64 - count));
        skip(count);
        return v;
    }
    // A number of that many bits. Those that begin with 0 are negative.
    int number(unsigned count) {
        int v = static_cast<int>(get(count));
        return count && v < 1 << (count - 1) ? v - (1 << count) + 1 : v;
    }
    // Goes on after the next marker, which has to be one of those for that.
    void restart() {
        bits_ = 0, count_ = 0;
        while (end_ - at_ >= 2 && at_[0] == 255 && at_[1] == 255) at_++;
        if (end_ - at_ < 2 || at_[0] != 255 || (at_[1] & 0xf8) != 0xd0) damaged();
        at_ += 2;
    }
    const std::uint8_t *place() const { return at_; }

private:
    void fill() {
        if (count_ >= 16) return;
        while (count_ <= 56 && at_ < end_) {
            const unsigned byte = *at_;
            if (byte == 255) { // which has a 0 after it, unless it is a marker
                if (end_ - at_ < 2 || at_[1]) return;
                at_++;
            }
            at_++;
            bits_ |= std::uint64_t{byte} << (56 - count_);
            count_ += 8;
        }
    }
    void skip(unsigned count) {
        if (count > count_) damaged();
        bits_ <<= count;
        count_ -= count;
    }
    const std::uint8_t *at_, *end_;
    std::uint64_t bits_ = 0; // the next ones, from the top
    unsigned count_ = 0;
};


struct Component {
    int id = 0, across = 1, down = 1; // blocks in each group, which is the unit in which all are stored
    int quantization = 0;
    int width = 0, height = 0;                 // of its own pixels
    int blocks_x = 0, blocks_y = 0;            // that these need
    std::size_t stride = 0, rows = 0;          // blocks that there is space for: whole groups
    std::vector<std::int16_t> coefficients;    // only of progressive files, where they come bit by bit
    std::vector<std::uint8_t> pixels;          // stride * 8 in a row
    std::array<std::uint16_t, 64> factors{};   // for the coefficients, at the time of the first scan
    bool seen = false;
    unsigned last = 0; // the first coefficient of the last block
    const Codes *first_codes = nullptr, *other_codes = nullptr; // of the scan
};

// From the coefficients of a block to 8 * 8 pixels: the method that libjpeg calls "islow". Damaged
// files can lead to numbers that are too large, which does no harm with unsigned ones.
using Wide = std::uint32_t;
constexpr int half_bits = 13;
template <int shift> void transform(const Wide *in, Wide *out, std::ptrdiff_t step) {
    auto at = [&](int i) { return in[i * step]; };
    Wide z = (at(2) + at(6)) * 4433, even2 = z - at(6) * 15137, even3 = z + at(2) * 6270;
    Wide even0 = (at(0) + at(4)) << half_bits, even1 = (at(0) - at(4)) << half_bits;
    const Wide even[] = {even0 + even3, even1 + even2, even1 - even2, even0 - even3};
    Wide a = at(7), b = at(5), c = at(3), d = at(1);
    Wide z1 = (a + d) * 7373, z2 = (b + c) * 20995, z3 = a + c, z4 = b + d, z5 = (z3 + z4) * 9633;
    z3 = z5 - z3 * 16069, z4 = z5 - z4 * 3196;
    const Wide odd[] = {d * 12299 - z1 + z4, c * 25172 - z2 + z3, b * 16819 - z2 + z4, a * 2446 - z1 + z3};
    auto rounded = [](Wide v) { return static_cast<Wide>(static_cast<std::int32_t>(v + (Wide{1} << (shift - 1))) >> shift); };
    for (int i = 0; i < 4; i++) out[i * step] = rounded(even[i] + odd[i]), out[(7 - i) * step] = rounded(even[i] - odd[i]);
}

std::uint8_t to_byte(int v) { return static_cast<std::uint8_t>(v & ~255 ? v < 0 ? 0 : 255 : v); }

void to_pixels(const std::int16_t *block, const std::array<std::uint16_t, 64> &factors, bool only_first, std::uint8_t *to, std::size_t stride) {
    auto value = [&](std::size_t i) { return static_cast<Wide>(block[i]) * factors[i]; };
    if (only_first) { // a single color, which is common
        std::uint8_t color = to_byte((static_cast<std::int32_t>((value(0) << 2) + 16) >> 5) + 128);
        for (int y = 0; y < 8; y++, to += stride) std::fill_n(to, 8, color);
        return;
    }
    Wide v[64];
    for (std::size_t x = 0; x < 8; x++) {
        for (std::size_t y = 0; y < 64; y += 8) v[x + y] = value(x + y);
        transform<half_bits - 2>(v + x, v + x, 8);
    }
    for (int y = 0; y < 8; y++, to += stride) {
        transform<half_bits + 5>(v + 8 * y, v + 8 * y, 1);
        for (int x = 0; x < 8; x++) to[x] = to_byte(static_cast<int>(v[8 * y + x]) + 128);
    }
}

// Which side of the photo is up, from 1 to 8, as cameras write it into their own kind of data.
int find_orientation(const std::uint8_t *p, std::size_t size) {
    if (size < 14 || std::string_view(reinterpret_cast<const char *>(p), 6) != std::string_view("Exif\0\0", 6)) return 1;
    p += 6, size -= 6;
    const bool small_first = p[0] == 'I';
    auto get16 = [&](std::size_t at) -> std::size_t { return small_first ? p[at] | p[at + 1] << 8 : p[at] << 8 | p[at + 1]; };
    auto get32 = [&](std::size_t at) { return small_first ? get16(at) | get16(at + 2) << 16 : get16(at) << 16 | get16(at + 2); };
    std::size_t at = get32(4);
    if (at > size - 2) return 1;
    std::size_t count = get16(at);
    at += 2;
    for (std::size_t i = 0; i < count && size - at >= 12; i++, at += 12)
        if (get16(at) == 0x112) return get16(at + 8) >= 1 && get16(at + 8) <= 8 ? static_cast<int>(get16(at + 8)) : 1;
    return 1;
}

Image turned(Image from, int orientation) {
    if (orientation == 1) return from;
    const int w = from.width, h = from.height;
    const bool sideways = orientation >= 5;
    Image to(sideways ? h : w, sideways ? w : h);
    const bool from_right = orientation == 2 || orientation == 3 || orientation == 7 || orientation == 8;
    const bool from_bottom = orientation == 3 || orientation == 4 || orientation == 6 || orientation == 7;
    std::uint32_t *out = to.pixels.data();
    for (int y = 0; y < to.height; y++)
        for (int x = 0; x < to.width; x++) {
            int from_x = sideways ? y : x, from_y = sideways ? x : y;
            *out++ = from.at(from_right ? w - 1 - from_x : from_x, from_bottom ? h - 1 - from_y : from_y);
        }
    return to;
}

class Decoder {
public:
    explicit Decoder(const Bytes &file) : at_(file.data() + 2), end_(file.data() + file.size()), size_(file.size()) {}

    Image decode() {
        while (true) {
            // Between the parts there may be anything, although there should not.
            while (at_ < end_ && !(at_[0] == 255 && end_ - at_ >= 2 && at_[1] != 0 && at_[1] != 255)) at_++;
            if (at_ == end_) {
                if (progressive_) damaged(); // or else only the marker of the end is missing
                break;
            }
            const unsigned marker = at_[1];
            at_ += 2;
            if (marker == 0xd9) break;                                    // the end
            if (marker == 1 || (marker >= 0xd0 && marker <= 0xd8)) continue; // these have no data
            if (end_ - at_ < 2) damaged();
            const std::size_t size = get16(at_);
            if (size < 2 || size > static_cast<std::size_t>(end_ - at_)) damaged();
            const std::uint8_t *data = at_ + 2;
            at_ += size;
            read_part(marker, data, size - 2);
        }
        if (components_.empty()) damaged();
        for (const Component &c : components_)
            if (!c.seen) damaged();
        if (progressive_)
            for (Component &c : components_) make_pixels(c);
        return turned(make_image(), orientation_);
    }

private:
    static std::size_t get16(const std::uint8_t *p) { return static_cast<std::size_t>(p[0] << 8 | p[1]); }

    void read_part(unsigned marker, const std::uint8_t *p, std::size_t size) {
        const std::string_view text(reinterpret_cast<const char *>(p), size);
        switch (marker) {
        case 0xc0: // the usual kind
        case 0xc1: // the same with more tables
        case 0xc2: read_header(marker == 0xc2, p, size); break;
        case 0xc4: read_codes(p, size); break;
        case 0xda: read_scan(p, size); break;
        case 0xdb: read_factors(p, size); break;
        case 0xdd:
            if (size != 2) damaged();
            restart_after_ = get16(p);
            break;
        case 0xe0: jfif_ = jfif_ || text.starts_with(std::string_view("JFIF\0", 5)); break;
        case 0xe1:
            if (orientation_ == 1) orientation_ = find_orientation(p, size);
            break;
        case 0xee:
            if (size >= 12 && text.starts_with("Adobe")) adobe_ = p[11];
            break;
        case 0xc3: case 0xc5: case 0xc6: case 0xc7: unsupported("lossless or hierarchical compression");
        case 0xc9: case 0xca: case 0xcb: case 0xcc: case 0xcd: case 0xce: case 0xcf: unsupported("arithmetic coding");
        case 0xdc: unsupported("their height at the end");
        default: break; // comments, color profiles and the like
        }
    }

    void read_header(bool progressive, const std::uint8_t *p, std::size_t size) {
        if (!components_.empty() || size < 6 || size != 6 + 3 * std::size_t{p[5]}) damaged();
        if (p[0] != 8) unsupported("more than 8 bits");
        progressive_ = progressive;
        height_ = static_cast<int>(get16(p + 1)), width_ = static_cast<int>(get16(p + 3));
        if (!height_) unsupported("their height at the end");
        if (!width_) damaged();
        if (std::int64_t{width_} * height_ > 1 << 28) throw std::runtime_error("the image is too large");
        if (p[5] != 1 && p[5] != 3 && p[5] != 4) unsupported("this number of colors");
        for (std::size_t i = 0; i < p[5]; i++) {
            const std::uint8_t *about = p + 6 + 3 * i;
            Component c;
            c.id = about[0], c.across = about[1] >> 4, c.down = about[1] & 15, c.quantization = about[2];
            if (c.across < 1 || c.across > 4 || c.down < 1 || c.down > 4 || c.quantization > 3) damaged();
            across_ = std::max(across_, c.across), down_ = std::max(down_, c.down);
            components_.push_back(std::move(c));
        }
        auto divide_up = [](int a, int b) { return (a + b - 1) / b; };
        groups_x_ = divide_up(width_, 8 * across_), groups_y_ = divide_up(height_, 8 * down_);
        std::size_t blocks = 0;
        for (Component &c : components_) {
            c.width = divide_up(width_ * c.across, across_), c.height = divide_up(height_ * c.down, down_);
            c.blocks_x = divide_up(c.width, 8), c.blocks_y = divide_up(c.height, 8);
            c.stride = static_cast<std::size_t>(groups_x_ * c.across), c.rows = static_cast<std::size_t>(groups_y_ * c.down);
            blocks += static_cast<std::size_t>(c.blocks_x) * static_cast<std::size_t>(c.blocks_y);
        }
        // Each block needs at least a bit, so a small file cannot ask for a lot of memory.
        if (blocks / 8 > size_) damaged();
        for (Component &c : components_) {
            if (progressive_) c.coefficients.resize(c.stride * c.rows * 64);
            c.pixels.resize(c.stride * c.rows * 64);
        }
    }

    void read_codes(const std::uint8_t *p, std::size_t size) {
        while (size) {
            if (size < 17 || p[0] & 0xec) damaged(); // four for the first coefficients, and four for the others
            std::size_t count = 0;
            for (int i = 1; i <= 16; i++) count += p[i];
            if (count > 256 || count > size - 17) damaged();
            codes_[p[0] >> 4][p[0] & 3] = std::make_unique<Codes>(p + 1, p + 17);
            p += 17 + count, size -= 17 + count;
        }
    }

    void read_factors(const std::uint8_t *p, std::size_t size) {
        while (size) {
            const std::size_t bytes = p[0] >> 4 ? 2 : 1;
            if (p[0] & 0xec || size < 1 + 64 * bytes) damaged();
            for (std::size_t i = 0; i < 64; i++)
                factors_[p[0] & 3][zigzag[i]] = static_cast<std::uint16_t>(bytes == 2 ? get16(p + 1 + 2 * i) : p[1 + i]);
            has_factors_[p[0] & 3] = true;
            p += 1 + 64 * bytes, size -= 1 + 64 * bytes;
        }
    }

    // A scan has all coefficients of some components, or in progressive files, a part of them.
    void read_scan(const std::uint8_t *p, std::size_t size) {
        if (components_.empty() || size < 1 || !p[0] || p[0] > components_.size() || size != 4 + 2 * std::size_t{p[0]}) damaged();
        if (++scans_ > 500) damaged(); // each could take long although it is small
        std::vector<Component *> parts;
        const std::uint8_t *about = p + 1 + 2 * p[0];
        start_ = about[0], stop_ = about[1], high_ = about[2] >> 4, low_ = about[2] & 15;
        if (!progressive_) start_ = 0, stop_ = 63, high_ = low_ = 0;
        else if (stop_ > 63 || start_ > stop_ || (start_ == 0 && stop_ != 0) || (start_ && p[0] != 1) || low_ > 13 || (high_ && high_ != low_ + 1)) damaged();
        for (std::size_t i = 0; i < p[0]; i++) {
            auto c = std::find_if(components_.begin(), components_.end(), [&](const Component &a) { return a.id == p[1 + 2 * i]; });
            if (c == components_.end() || std::find(parts.begin(), parts.end(), &*c) != parts.end()) damaged();
            const unsigned tables = p[2 + 2 * i];
            if (tables & 0xcc) damaged();
            c->first_codes = codes_[0][tables >> 4].get();
            c->other_codes = codes_[1][tables & 3].get();
            if ((start_ == 0 && !high_ && !c->first_codes) || (stop_ && !c->other_codes)) damaged();
            if (!c->seen) {
                if (start_ || high_ || !has_factors_[c->quantization]) damaged(); // the first coefficients have to come first
                c->factors = factors_[c->quantization];
                c->seen = true;
            }
            parts.push_back(&*c);
        }

        Bits bits(at_, end_);
        const bool alone = parts.size() == 1; // then there are no groups
        const int columns = alone ? parts[0]->blocks_x : groups_x_, rows = alone ? parts[0]->blocks_y : groups_y_;
        std::size_t until_restart = restart_after_;
        begin_section(parts);
        for (int y = 0; y < rows; y++)
            for (int x = 0; x < columns; x++) {
                if (restart_after_ && !until_restart--) {
                    bits.restart();
                    begin_section(parts);
                    until_restart = restart_after_ - 1;
                }
                if (alone) read_block(bits, *parts[0], x, y);
                else
                    for (Component *c : parts)
                        for (int v = 0; v < c->down; v++)
                            for (int h = 0; h < c->across; h++) read_block(bits, *c, x * c->across + h, y * c->down + v);
            }
        at_ = bits.place();
    }

    void begin_section(const std::vector<Component *> &parts) {
        for (Component *c : parts) c->last = 0;
        empty_blocks_ = 0;
    }

    void read_block(Bits &bits, Component &c, int x, int y) {
        const std::size_t column = static_cast<std::size_t>(x), row = static_cast<std::size_t>(y);
        if (progressive_) {
            std::int16_t *block = c.coefficients.data() + (row * c.stride + column) * 64;
            if (!start_) read_first(bits, c, block);
            else if (!high_) read_others(bits, c, block);
            else refine_others(bits, c, block);
            return;
        }
        std::int16_t block[64] = {};
        read_first(bits, c, block);
        int k = 1;
        while (k < 64) {
            const unsigned v = bits.code(*c.other_codes), size = v & 15;
            if (!size) {
                if (v != 0xf0) break; // the rest is 0
                k += 16;
                continue;
            }
            k += static_cast<int>(v >> 4);
            if (k > 63) damaged();
            block[zigzag[k++]] = static_cast<std::int16_t>(bits.number(size));
        }
        to_pixels(block, c.factors, k == 1, c.pixels.data() + row * 8 * c.stride * 8 + column * 8, c.stride * 8);
    }

    // The first coefficient of a block, as the difference to the last one, or one more bit of it.
    void read_first(Bits &bits, Component &c, std::int16_t *block) {
        if (high_) {
            if (bits.get(1)) block[0] = static_cast<std::int16_t>(block[0] | 1 << low_);
            return;
        }
        const unsigned size = bits.code(*c.first_codes);
        if (size > 15) damaged();
        c.last += static_cast<unsigned>(bits.number(size));
        block[0] = static_cast<std::int16_t>(c.last << low_);
    }

    // How many blocks have nothing more in this scan, if a code says so.
    unsigned count_empty(Bits &bits, unsigned size) { return (1u << size) + bits.get(size); }

    void read_others(Bits &bits, Component &c, std::int16_t *block) {
        if (empty_blocks_) return void(empty_blocks_--);
        for (int k = start_; k <= stop_; k++) {
            const unsigned v = bits.code(*c.other_codes), zeros = v >> 4, size = v & 15;
            if (!size && zeros < 15) return void(empty_blocks_ = count_empty(bits, zeros) - 1);
            k += static_cast<int>(zeros);
            if (!size) continue;
            if (k > stop_) damaged();
            block[zigzag[k]] = static_cast<std::int16_t>(bits.number(size) * (1 << low_));
        }
    }

    // One more bit of the coefficients that are not 0 yet, and new ones between them.
    void refine_others(Bits &bits, Component &c, std::int16_t *block) {
        const int bit = 1 << low_;
        auto refine = [&](std::int16_t &v) {
            if (bits.get(1) && !(v & bit)) v = static_cast<std::int16_t>(v + (v > 0 ? bit : -bit));
        };
        int k = start_;
        while (!empty_blocks_ && k <= stop_) {
            const unsigned v = bits.code(*c.other_codes), size = v & 15;
            unsigned zeros = v >> 4;
            int added = 0;
            if (size > 1) damaged();
            if (size) added = bits.get(1) ? bit : -bit;
            else if (zeros < 15) {
                empty_blocks_ = count_empty(bits, zeros);
                break;
            }
            for (; k <= stop_; k++) {
                std::int16_t &old = block[zigzag[k]];
                if (old) refine(old);
                else if (!zeros--) {
                    old = static_cast<std::int16_t>(added);
                    k++;
                    break;
                }
            }
        }
        if (!empty_blocks_) return;
        for (; k <= stop_; k++)
            if (std::int16_t &old = block[zigzag[k]]) refine(old);
        empty_blocks_--;
    }

    void make_pixels(Component &c) {
        for (std::size_t y = 0; y < static_cast<std::size_t>(c.blocks_y); y++)
            for (std::size_t x = 0; x < static_cast<std::size_t>(c.blocks_x); x++) {
                const std::int16_t *block = c.coefficients.data() + (y * c.stride + x) * 64;
                const bool only_first = std::all_of(block + 1, block + 64, [](std::int16_t v) { return v == 0; });
                to_pixels(block, c.factors, only_first, c.pixels.data() + y * 8 * c.stride * 8 + x * 8, c.stride * 8);
            }
        c.coefficients = {};
    }

    // A row of the image, from a component that may have fewer pixels. Between them, the values
    // change evenly in the cases that are common.
    const std::uint8_t *row_of(const Component &c, int y, std::vector<std::uint8_t> &space) const {
        auto row = [&](int i) { return c.pixels.data() + static_cast<std::size_t>(std::clamp(i, 0, c.height - 1)) * c.stride * 8; };
        const bool half_x = c.across * 2 == across_, half_y = c.down * 2 == down_, same_x = c.across == across_, same_y = c.down == down_;
        if (same_x && same_y) return row(y);
        std::uint8_t *out = space.data();
        auto byte = [](int v) { return static_cast<std::uint8_t>(v); };
        const int last = c.width - 1;
        if (half_x && same_y && c.width > 2) {
            const std::uint8_t *in = row(y);
            *out++ = in[0];
            *out++ = byte((in[0] * 3 + in[1] + 2) >> 2);
            for (int x = 1; x < last; x++) {
                *out++ = byte((in[x] * 3 + in[x - 1] + 1) >> 2);
                *out++ = byte((in[x] * 3 + in[x + 1] + 2) >> 2);
            }
            *out++ = byte((in[last] * 3 + in[last - 1] + 1) >> 2);
            *out = in[last];
        } else if (same_x && half_y) {
            const std::uint8_t *near = row(y / 2), *far = row(y % 2 ? y / 2 + 1 : y / 2 - 1);
            for (int x = 0; x <= last; x++) out[x] = byte((near[x] * 3 + far[x] + 1 + y % 2) >> 2);
        } else if (half_x && half_y && c.width > 2) {
            const std::uint8_t *near = row(y / 2), *far = row(y % 2 ? y / 2 + 1 : y / 2 - 1);
            int before = 0, here = near[0] * 3 + far[0], next = near[1] * 3 + far[1];
            *out++ = byte((here * 4 + 8) >> 4);
            *out++ = byte((here * 3 + next + 7) >> 4);
            for (int x = 1; x < last; x++) {
                before = here, here = next, next = near[x + 1] * 3 + far[x + 1];
                *out++ = byte((here * 3 + before + 8) >> 4);
                *out++ = byte((here * 3 + next + 7) >> 4);
            }
            *out++ = byte((next * 3 + here + 8) >> 4);
            *out = byte((next * 4 + 7) >> 4);
        } else {
            const std::uint8_t *in = row(y * c.down / down_);
            for (int x = 0; x < width_; x++) out[x] = in[x * c.across / across_];
        }
        return space.data();
    }

    Image make_image() const {
        const std::size_t count = components_.size();
        // Whether the colors are brightness, blue and red, instead of red, green and blue. With four,
        // the first three are inverted in the first case.
        bool from_brightness = true;
        if (count == 3) {
            if (!jfif_ && adobe_ >= 0) from_brightness = adobe_ != 0;
            else if (!jfif_) from_brightness = !(components_[0].id == 'R' && components_[1].id == 'G' && components_[2].id == 'B');
        } else if (count == 4) from_brightness = adobe_ > 0;

        struct Tables { // what blue and red add to the colors; for green, both as multiples of 65536
            int red[256], blue[256], green_of_red[256], green_of_blue[256];
        };
        static const Tables tables = [] {
            Tables t;
            for (int i = 0; i < 256; i++) {
                t.red[i] = (91881 * (i - 128) + 32768) >> 16;
                t.blue[i] = (116130 * (i - 128) + 32768) >> 16;
                t.green_of_red[i] = -46802 * (i - 128);
                t.green_of_blue[i] = -22554 * (i - 128) + 32768;
            }
            return t;
        }();

        Image image(width_, height_);
        std::uint32_t *out = image.pixels.data();
        // Some rows are a bit longer than the image.
        std::vector<std::uint8_t> space[4];
        for (std::size_t i = 0; i < count; i++) space[i].resize(static_cast<std::size_t>(width_) + 8);
        for (int y = 0; y < height_; y++) {
            const std::uint8_t *in[4] = {};
            for (std::size_t i = 0; i < count; i++) in[i] = row_of(components_[i], y, space[i]);
            for (int x = 0; x < width_; x++) {
                int r = in[0][x], g = r, b = r;
                if (count >= 3) {
                    g = in[1][x], b = in[2][x];
                    if (from_brightness) {
                        const int brightness = r, blue = g, red = b;
                        r = to_byte(brightness + tables.red[red]);
                        g = to_byte(brightness + ((tables.green_of_blue[blue] + tables.green_of_red[red]) >> 16));
                        b = to_byte(brightness + tables.blue[blue]);
                    }
                }
                if (count == 4) { // cyan, magenta, yellow and black; Adobe's programs store how much is missing
                    int k = in[3][x];
                    if (from_brightness) r = 255 - r, g = 255 - g, b = 255 - b;
                    if (adobe_ < 0) r = 255 - r, g = 255 - g, b = 255 - b, k = 255 - k;
                    r = (r * k + 127) / 255, g = (g * k + 127) / 255, b = (b * k + 127) / 255;
                }
                *out++ = static_cast<std::uint32_t>(r | g << 8 | b << 16) | 0xff000000;
            }
        }
        return image;
    }

    const std::uint8_t *at_, *end_;
    std::size_t size_;
    int width_ = 0, height_ = 0;
    int across_ = 1, down_ = 1;       // the most of all components
    int groups_x_ = 0, groups_y_ = 0;
    bool progressive_ = false, jfif_ = false;
    int adobe_ = -1; // how Adobe's programs changed the colors, if one of them wrote the file
    int orientation_ = 1, scans_ = 0;
    std::vector<Component> components_;
    std::unique_ptr<Codes> codes_[2][4];
    std::array<std::uint16_t, 64> factors_[4] = {};
    bool has_factors_[4] = {};
    std::size_t restart_after_ = 0;
    // Of a progressive scan: the coefficients that it has, and their bits
    int start_ = 0, stop_ = 63, high_ = 0, low_ = 0;
    unsigned empty_blocks_ = 0;
};

} // namespace

bool is_jpeg(const Bytes &file) { return file.size() > 3 && file[0] == 255 && file[1] == 0xd8 && file[2] == 255; }

Image decode_jpeg(const Bytes &file) { return Decoder(file).decode(); }

} // namespace gesso

// PNG files.
#include "formats.h"
#include "inflate.h"
#include "pixels.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <stdexcept>
#include <string_view>

namespace gesso {

namespace {

void put32(Bytes &out, std::uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<std::uint8_t>(v >> shift));
}

std::uint32_t crc32(const std::uint8_t *p, std::size_t n) {
    static const std::array<std::uint32_t, 256> table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t i = 0; i < 256; i++) {
            t[i] = i;
            for (int k = 0; k < 8; k++) t[i] = t[i] >> 1 ^ (t[i] & 1 ? 0xedb88320u : 0);
        }
        return t;
    }();
    std::uint32_t c = ~0u;
    while (n--) c = table[(c ^ *p++) & 255] ^ c >> 8;
    return ~c;
}

std::uint32_t adler32(const Bytes &data) {
    std::uint32_t a = 1, b = 0;
    for (std::size_t i = 0; i < data.size();) {
        // as many as fit in 32 bits before the remainder is needed
        for (std::size_t end = std::min(data.size(), i + 5552); i < end; i++) b += a += data[i];
        a %= 65521, b %= 65521;
    }
    return b << 16 | a;
}

std::uint32_t get32(const std::uint8_t *p) {
    return std::uint32_t{p[0]} << 24 | std::uint32_t{p[1]} << 16 | std::uint32_t{p[2]} << 8 | p[3];
}

void chunk(Bytes &out, const char *type, const Bytes &data) {
    put32(out, static_cast<std::uint32_t>(data.size()));
    std::size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    put32(out, crc32(out.data() + start, out.size() - start));
}

} // namespace

// Writing. The data is stored without compression.
std::vector<std::uint8_t> Image::encode_png() const {
    Bytes rows;
    rows.reserve(pixels.size() * 4 + static_cast<std::size_t>(height));
    for (std::size_t i = 0; i < pixels.size(); i++) {
        if (i % static_cast<std::size_t>(width) == 0) rows.push_back(0); // no filter
        std::uint32_t p = pixels[i], a = p >> 24;
        for (int shift = 0; shift < 24; shift += 8) // PNG does not have the alpha multiplied in
            rows.push_back(static_cast<std::uint8_t>(a ? std::min(((p >> shift & 255) * 255 + a / 2) / a, 255u) : 0));
        rows.push_back(static_cast<std::uint8_t>(a));
    }

    Bytes data = {0x78, 0x01};
    data.reserve(rows.size() + rows.size() / 65535 * 5 + 16);
    for (std::size_t i = 0; i == 0 || i < rows.size(); i += 65535) {
        std::size_t n = std::min<std::size_t>(rows.size() - i, 65535);
        data.push_back(i + n == rows.size()); // the last block?
        for (std::size_t v : {n, ~n}) data.push_back(v & 255), data.push_back(v >> 8 & 255);
        data.insert(data.end(), rows.data() + i, rows.data() + i + n);
    }
    put32(data, adler32(rows));

    Bytes header;
    put32(header, static_cast<std::uint32_t>(width));
    put32(header, static_cast<std::uint32_t>(height));
    header.insert(header.end(), {8, 6, 0, 0, 0}); // 8 bits, RGBA

    Bytes out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    chunk(out, "IHDR", header);
    chunk(out, "IDAT", data);
    chunk(out, "IEND", {});
    return out;
}

bool Image::save_png(const std::string &file) const {
    Bytes data = encode_png();
    std::FILE *f = std::fopen(file.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    return std::fclose(f) == 0 && ok;
}

// Reading.

namespace {

// What a file has, before its pixels are made.
struct Png {
    std::size_t width = 0, height = 0, bits = 0, channels = 0;
    bool palette = false, gray = false, interlaced = false;
    std::vector<std::uint32_t> colors; // of the palette, as pixels
    bool has_clear = false;            // whether one color, of these samples, is transparent
    std::uint32_t clear[3] = {};
    Bytes packed;

    std::size_t row_bytes(std::size_t pixels) const { return (pixels * bits * channels + 7) / 8; }
};

struct Pass { // of an interlaced image: the first pixel, and the steps to the next
    std::size_t x, y, step_x, step_y;
    std::size_t columns(std::size_t width) const { return (width + step_x - 1 - x) / step_x; }
    std::size_t rows(std::size_t height) const { return (height + step_y - 1 - y) / step_y; }
};
constexpr Pass passes[] = {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4}, {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}};
constexpr Pass whole = {0, 0, 1, 1};

[[noreturn]] void damaged() { throw std::runtime_error("the PNG file is damaged"); }

void read_header(Png &png, const std::uint8_t *p, std::size_t size) {
    if (size != 13) damaged();
    png.width = get32(p), png.height = get32(p + 4), png.bits = p[8];
    unsigned kind = p[9], bits = p[8];
    constexpr std::uint8_t channels[] = {1, 0, 3, 1, 2, 0, 4};
    // For each kind of color, the numbers of bits that are allowed; all are powers of two.
    constexpr std::uint8_t allowed[] = {1 | 2 | 4 | 8 | 16, 0, 8 | 16, 1 | 2 | 4 | 8, 8 | 16, 0, 8 | 16};
    if (kind > 6 || !(allowed[kind] & bits) || (bits & (bits - 1)) || p[10] || p[11] || p[12] > 1 || !png.width || !png.height) damaged();
    if (std::uint64_t{png.width} * png.height > 1 << 28) throw std::runtime_error("the image is too large");
    png.channels = channels[kind];
    png.palette = kind == 3;
    png.gray = kind == 0 || kind == 4;
    png.interlaced = p[12];
}

Png read_chunks(const Bytes &file) {
    Png png;
    for (std::size_t at = 8; at < file.size();) {
        if (file.size() - at < 12) damaged();
        const std::uint8_t *p = file.data() + at + 8;
        std::size_t size = get32(p - 8);
        if (size > file.size() - at - 12) damaged();
        at += size + 12;
        std::string_view type(reinterpret_cast<const char *>(p - 4), 4);
        bool optional = type[0] & 32;
        if (type == "IHDR" ? png.width != 0 : !png.width) damaged(); // it has to be the first, and there is only one
        if (crc32(p - 4, size + 4) != get32(p + size)) {
            if (optional) continue;
            damaged();
        }
        if (type == "IHDR") read_header(png, p, size);
        else if (type == "PLTE") {
            if (size % 3 || size > 768) damaged();
            for (std::size_t i = 0; i < size; i += 3) png.colors.push_back(p[i] | std::uint32_t{p[i + 1]} << 8 | std::uint32_t{p[i + 2]} << 16 | 0xff000000);
        } else if (type == "tRNS") { // the alpha of the palette, or the color that is transparent
            if (png.palette) for (std::size_t i = 0; i < std::min(size, png.colors.size()); i++) png.colors[i] = scale(png.colors[i], p[i]);
            else if (png.channels % 2 && size == 2 * png.channels) {
                png.has_clear = true;
                for (std::size_t i = 0; i < png.channels; i++) png.clear[i] = (std::uint32_t{p[2 * i]} << 8 | p[2 * i + 1]) & ((1u << png.bits) - 1);
            }
        } else if (type == "IDAT") png.packed.insert(png.packed.end(), p, p + size);
        else if (type == "IEND") break;
        else if (!optional) damaged();
    }
    if (!png.width || (png.palette && png.colors.empty())) damaged();
    if (png.palette) png.colors.resize(256, 0xff000000);
    return png;
}

// Each row says how it differs from the pixel to the left and the row above.
void unfilter(int filter, std::uint8_t *row, const std::uint8_t *above, std::size_t size, std::size_t pixel) {
    auto left = [&](std::size_t i) { return i < pixel ? 0 : row[i - pixel]; };
    auto add = [&](std::size_t i, int v) { row[i] = static_cast<std::uint8_t>(row[i] + v); };
    switch (filter) {
    case 0: break;
    case 1: for (std::size_t i = pixel; i < size; i++) add(i, row[i - pixel]); break;
    case 2: for (std::size_t i = 0; i < size; i++) add(i, above[i]); break;
    case 3: for (std::size_t i = 0; i < size; i++) add(i, (left(i) + above[i]) / 2); break;
    case 4:
        for (std::size_t i = 0; i < size; i++) {
            int a = left(i), b = above[i], c = i < pixel ? 0 : above[i - pixel];
            int to_a = std::abs(b - c), to_b = std::abs(a - c), to_c = std::abs(a + b - 2 * c);
            add(i, to_a <= to_b && to_a <= to_c ? a : to_b <= to_c ? b : c);
        }
        break;
    default: damaged();
    }
}

// Turns a row into pixels, which are that many apart.
void read_row(const Png &png, const std::uint8_t *row, std::size_t count, std::uint32_t *to, std::size_t apart) {
    auto sample = [&](std::size_t i) -> std::uint32_t {
        if (png.bits == 8) return row[i];
        if (png.bits == 16) return std::uint32_t{row[2 * i]} << 8 | row[2 * i + 1];
        return static_cast<std::uint32_t>(row[i * png.bits / 8] >> (8 - png.bits - i * png.bits % 8)) & ((1u << png.bits) - 1);
    };
    auto byte = [&](std::uint32_t v) { return png.bits == 8 ? v : png.bits == 16 ? (v * 255 + 32895) >> 16 : v * 255 / ((1u << png.bits) - 1); };
    for (std::size_t x = 0; x < count; x++, to += apart) {
        if (png.palette) {
            *to = png.colors[sample(x)];
            continue;
        }
        std::uint32_t v[4];
        bool clear = png.has_clear;
        for (std::size_t c = 0; c < png.channels; c++) {
            v[c] = sample(x * png.channels + c);
            clear = clear && v[c] == png.clear[c];
        }
        std::uint32_t alpha = png.channels % 2 ? 255 : byte(v[png.channels - 1]);
        std::uint32_t r = byte(v[0]), g = png.gray ? r : byte(v[1]), b = png.gray ? r : byte(v[2]);
        std::uint32_t color = r | g << 8 | b << 16 | 0xff000000;
        *to = clear ? 0 : alpha == 255 ? color : scale(color, alpha);
    }
}

} // namespace

bool is_png(const Bytes &file) {
    constexpr std::uint8_t signature[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    return file.size() >= 8 && std::equal(signature, signature + 8, file.begin());
}

Image decode_png(const Bytes &file) {
    Png png = read_chunks(file);
    const Pass *first = png.interlaced ? passes : &whole, *last = png.interlaced ? std::end(passes) : first + 1;
    std::size_t size = 0;
    for (const Pass *p = first; p < last; p++)
        if (std::size_t columns = p->columns(png.width)) size += p->rows(png.height) * (1 + png.row_bytes(columns));

    // Two bytes in front of the packed data say how it is packed.
    const Bytes &packed = png.packed;
    if (packed.size() < 2 || (packed[0] & 15) != 8 || (packed[0] << 8 | packed[1]) % 31 || packed[1] & 32) damaged();
    Bytes data = inflate(packed.data() + 2, packed.size() - 2, size);

    Image image(static_cast<int>(png.width), static_cast<int>(png.height));
    std::uint8_t *row = data.data();
    for (const Pass *p = first; p < last; p++) {
        std::size_t columns = p->columns(png.width), bytes = png.row_bytes(columns);
        if (!columns) continue;
        const Bytes nothing(bytes);
        const std::uint8_t *above = nothing.data();
        for (std::size_t y = p->y; y < png.height; y += p->step_y) {
            int filter = *row++;
            unfilter(filter, row, above, bytes, std::max<std::size_t>(png.bits * png.channels / 8, 1));
            read_row(png, row, columns, image.pixels.data() + y * png.width + p->x, p->step_x);
            above = row;
            row += bytes;
        }
    }
    return image;
}

} // namespace gesso

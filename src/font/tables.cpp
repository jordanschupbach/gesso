#include "tables.h"
#include <cstring>

namespace gesso::font {

int count(Bytes file) {
    std::uint32_t kind = file.u32(0);
    if (kind == 0x74746366) return static_cast<int>(std::min(file.u32(8), 1000u)); // "ttcf"
    return kind == 0x00010000 || kind == 0x4f54544f || kind == 0x74727565; // TrueType, "OTTO", "true"
}

Bytes table(Bytes file, int index, const char *tag) {
    std::size_t start = file.u32(0) == 0x74746366 ? file.u32(12 + 4 * static_cast<std::size_t>(index)) : 0;
    Bytes directory = file.from(start);
    for (std::size_t i = 0, n = static_cast<std::size_t>(directory.u16(4)); i < n; i++) {
        Bytes entry = directory.part(12 + 16 * i, 16);
        if (entry.size == 16 && !std::memcmp(entry.data, tag, 4)) return file.part(entry.u32(8), entry.u32(12));
    }
    return {};
}

// ---- characters ----

CharacterMap::CharacterMap(Bytes cmap) {
    int best = 0;
    for (std::size_t i = 0, n = static_cast<std::size_t>(cmap.u16(2)); i < n; i++) {
        int platform = cmap.u16(4 + 8 * i), encoding = cmap.u16(6 + 8 * i), score = 0;
        Bytes map = cmap.from(cmap.u32(8 + 8 * i));
        int format = map.u16(0);
        if (format != 4 && format != 6 && format != 12) continue;
        if (platform == 3 && encoding == 10) score = 5; // all of Unicode
        else if (platform == 0) score = format == 12 ? 4 : 2;
        else if (platform == 3 && encoding == 1) score = 3;
        else if (platform == 3 && encoding == 0) score = 1; // symbols
        if (score <= best) continue;
        best = score;
        map_ = map;
        symbol_ = score == 1;
    }
}

int CharacterMap::glyph(char32_t c) const {
    int g = lookup(c);
    return !g && symbol_ && c < 256 ? lookup(0xf000 + c) : g; // where symbol fonts keep them
}

std::vector<std::pair<char32_t, char32_t>> CharacterMap::ranges() const {
    std::vector<std::pair<char32_t, char32_t>> ranges;
    auto add = [&](std::uint32_t first, std::uint32_t last) {
        if (first > last || last > 0x10ffff) return;
        if (!ranges.empty() && ranges.back().second + 1 == first) ranges.back().second = last;
        else ranges.push_back({first, last});
    };
    int format = map_.u16(0);
    if (format == 6) add(map_.number(6, 2), map_.number(6, 2) + map_.number(8, 2) - 1);
    if (format == 12)
        for (std::size_t i = 0, n = std::min(static_cast<std::size_t>(map_.u32(12)), map_.size / 12); i < n; i++) add(map_.u32(16 + 12 * i), map_.u32(20 + 12 * i));
    if (format == 4) {
        std::size_t bytes = map_.number(6, 2) & ~1u;
        for (std::size_t at = 0; at < bytes; at += 2)
            if (std::uint32_t last = map_.number(14 + at, 2); last != 0xffff) add(map_.number(16 + bytes + at, 2), last);
    }
    return ranges;
}

int CharacterMap::lookup(std::uint32_t c) const {
    int format = map_.u16(0);
    if (format == 6) {
        std::uint32_t first = map_.number(6, 2);
        return c >= first && c - first < map_.number(8, 2) ? map_.u16(10 + 2 * (c - first)) : 0;
    }
    if (format == 12) { // groups: first character, last character, first glyph
        std::uint32_t low = 0, high = std::min(map_.u32(12), static_cast<std::uint32_t>(map_.size / 12));
        while (low < high) {
            std::uint32_t middle = (low + high) / 2;
            Bytes group = map_.from(16 + 12 * static_cast<std::size_t>(middle));
            if (c < group.u32(0)) high = middle;
            else if (c > group.u32(4)) low = middle + 1;
            else return static_cast<int>((group.u32(8) + (c - group.u32(0))) & 0xffff);
        }
        return 0;
    }
    if (format != 4 || c > 0xffff) return 0;
    // Segments, in four arrays: last character, first character, difference to the glyph, offset
    // of a list of glyphs.
    std::size_t bytes = map_.number(6, 2) & ~1u, low = 0, high = bytes / 2;
    while (low < high) {
        std::size_t middle = (low + high) / 2;
        if (map_.number(14 + 2 * middle, 2) < c) low = middle + 1;
        else high = middle;
    }
    if (low == bytes / 2) return 0;
    std::size_t first = 16 + bytes + 2 * low, delta = first + bytes, offset = delta + bytes;
    if (c < map_.number(first, 2)) return 0;
    int g = static_cast<int>(c);
    if (map_.u16(offset)) {
        g = map_.u16(offset + map_.number(offset, 2) + 2 * (c - map_.number(first, 2)));
        if (!g) return 0;
    }
    return (g + map_.u16(delta)) & 0xffff;
}

// ---- kerning ----

Kerning::Kerning(Bytes kern) {
    if (kern.u16(0)) return;
    std::size_t at = 4;
    for (int i = 0, n = kern.u16(2); i < n && at < kern.size; i++) {
        Bytes t = kern.from(at);
        if ((t.u8(4) == 0 || t.u8(4) == 2) && (t.u8(5) & 7) == 1) tables_.push_back(t); // for horizontal text, by pairs or by classes
        at += std::max(t.number(2, 2), 14u);
    }
}

int Kerning::between(int left, int right) const {
    int sum = 0;
    std::uint32_t pair = static_cast<std::uint32_t>(left) << 16 | static_cast<std::uint32_t>(right);
    for (Bytes t : tables_) {
        if (t.u8(4) == 2) {
            // Where the value is: the row of the left glyph and then the column of the right one.
            auto offset = [&](Bytes classes, int glyph) {
                int i = glyph - classes.u16(0);
                return i >= 0 && i < classes.u16(2) ? classes.u16(4 + 2 * static_cast<std::size_t>(i)) : 0;
            };
            int row = offset(t.follow(8), left), column = offset(t.follow(10), right);
            if (row >= t.u16(12)) sum += t.i16(static_cast<std::size_t>(row + column));
            continue;
        }
        int i = search(t.u16(6), pair, [&](int k) { return t.u32(14 + 6 * static_cast<std::size_t>(k)); });
        if (i >= 0) sum += t.i16(18 + 6 * static_cast<std::size_t>(i));
    }
    return sum;
}

} // namespace gesso::font

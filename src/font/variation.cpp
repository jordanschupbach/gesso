#include "variation.h"
#include <cmath>

namespace gesso::font {

static float fixed14(Bytes b, std::size_t at) { return static_cast<float>(b.i16(at)) / 16384; }
static float fixed16(Bytes b, std::size_t at) { return static_cast<float>(static_cast<std::int32_t>(b.u32(at))) / 65536; }
static float rounded(float v) { return std::round(v * 65536) / 65536; }

std::vector<Axis> read_axes(Bytes fvar) {
    std::vector<Axis> axes;
    Bytes list = fvar.follow(4);
    const std::size_t each = static_cast<std::size_t>(fvar.u16(10));
    for (std::size_t i = 0; i < static_cast<std::size_t>(fvar.u16(8)) && i < 64 && each >= 20; i++) {
        Bytes a = list.from(i * each);
        float usual = fixed16(a, 8);
        axes.push_back({a.u32(0), std::min(fixed16(a, 4), usual), usual, std::max(fixed16(a, 12), usual)});
    }
    return axes;
}

// The axis is stretched in some parts, along lines between pairs of numbers.
static float stretch(Bytes pairs, std::size_t n, float v) {
    auto from = [&](std::size_t i) { return fixed14(pairs, 4 * i); };
    auto to = [&](std::size_t i) { return fixed14(pairs, 4 * i + 2); };
    if (!n) return v;
    if (v <= from(0)) return v - from(0) + to(0);
    std::size_t i = 1;
    while (i < n && v > from(i)) i++;
    if (i == n) return v - from(n - 1) + to(n - 1);
    if (v == from(i) || from(i) == from(i - 1)) return to(i);
    return to(i - 1) + (to(i) - to(i - 1)) * (v - from(i - 1)) / (from(i) - from(i - 1));
}

Place find_place(const std::vector<Axis> &axes, const std::vector<float> &values, Bytes avar) {
    Place place(axes.size());
    std::size_t at = 8;
    for (std::size_t i = 0; i < axes.size(); i++) {
        const Axis &a = axes[i];
        float v = std::clamp(values[i], a.least, a.most) - a.usual;
        if (v != 0) v /= v < 0 ? a.usual - a.least : a.most - a.usual;
        v = rounded(v);
        if (avar && i < static_cast<std::size_t>(avar.u16(6))) {
            const std::size_t n = static_cast<std::size_t>(avar.u16(at));
            v = rounded(stretch(avar.from(at + 2), n, v));
            at += 2 + 4 * n;
        }
        place[i] = std::clamp(std::floor(v * 16384 + 0.5f) / 16384, -1.0f, 1.0f); // as precise as the tables are
    }
    if (avar.u16(0) == 2 && avar.u32(at + 4)) { // and then they depend on each other
        VariationStore store(avar.from(avar.u32(at + 4)), place);
        Bytes map = avar.u32(at) ? avar.from(avar.u32(at)) : Bytes{};
        Place moved = place;
        for (std::size_t i = 0; i < place.size(); i++) {
            auto [list, item] = find_change(map, static_cast<std::uint32_t>(i));
            moved[i] = std::clamp(place[i] + std::round(store.change(list, item)) / 16384, -1.0f, 1.0f);
        }
        place = moved;
    }
    if (std::all_of(place.begin(), place.end(), [](float v) { return v == 0; })) place.clear();
    return place;
}

VariationStore::VariationStore(Bytes store, const Place &place) : store_(store) {
    Bytes list = store.from(store.u32(2));
    const std::size_t axes = static_cast<std::size_t>(list.u16(0)), n = static_cast<std::size_t>(list.u16(2));
    if (!store.u32(2)) return;
    for (std::size_t r = 0; r < n && 4 + 6 * axes * r < list.size; r++) {
        float factor = 1;
        for (std::size_t a = 0; a < axes && factor != 0; a++) {
            Bytes b = list.from(4 + 6 * (axes * r + a));
            const float start = fixed14(b, 0), peak = fixed14(b, 2), end = fixed14(b, 4), v = coordinate(place, a);
            if (peak == 0 || v == peak || start > peak || peak > end || (start < 0 && end > 0)) continue;
            if (v <= start || v >= end) factor = 0;
            else factor *= v < peak ? (v - start) / (peak - start) : (end - v) / (end - peak);
        }
        regions_.push_back(factor);
    }
}

Bytes VariationStore::list(int i) const {
    const std::size_t at = 8 + 4 * static_cast<std::size_t>(i);
    return i >= 0 && i < store_.u16(6) && store_.u32(at) ? store_.from(store_.u32(at)) : Bytes{};
}

std::vector<float> VariationStore::factors(int i) const {
    std::vector<float> all;
    Bytes l = list(i);
    for (std::size_t k = 0; k < static_cast<std::size_t>(l.u16(4)) && 6 + 2 * k < l.size; k++) {
        const std::size_t region = static_cast<std::size_t>(l.u16(6 + 2 * k));
        all.push_back(region < regions_.size() ? regions_[region] : 0);
    }
    return all;
}

float VariationStore::change(int which, int item) const {
    Bytes l = list(which);
    if (!l || item < 0 || item >= l.u16(0)) return 0;
    // The first changes of each item have twice as many bytes as the others.
    const std::size_t n = static_cast<std::size_t>(l.u16(4)), wide = static_cast<std::size_t>(l.u16(2) & 0x7fff), bytes = l.u16(2) & 0x8000 ? 2 : 1;
    const std::size_t each = bytes * (n + std::min(wide, n));
    std::size_t at = 6 + 2 * n + each * static_cast<std::size_t>(item);
    float sum = 0;
    for (std::size_t k = 0; k < n; k++) {
        const std::size_t size = k < wide ? 2 * bytes : bytes, region = static_cast<std::size_t>(l.u16(6 + 2 * k));
        const float factor = region < regions_.size() ? regions_[region] : 0;
        if (factor != 0) sum += factor * static_cast<float>(size == 1 ? l.i8(at) : size == 2 ? l.i16(at) : static_cast<std::int32_t>(l.u32(at)));
        at += size;
    }
    return sum;
}

std::pair<int, int> find_change(Bytes map, std::uint32_t index) {
    if (!map) return {static_cast<int>(index >> 16), static_cast<int>(index & 0xffff)};
    const std::size_t wide = map.u8(0) ? 4 : 2, n = map.number(2, wide), bytes = static_cast<std::size_t>(map.u8(1) >> 4 & 3) + 1;
    const int bits = (map.u8(1) & 15) + 1;
    if (!n) return {-1, -1};
    const std::uint32_t entry = map.number(2 + wide + bytes * std::min(std::size_t{index}, n - 1), bytes);
    return {static_cast<int>(entry >> bits & 0xffff), static_cast<int>(entry & ((1u << bits) - 1))};
}

} // namespace gesso::font

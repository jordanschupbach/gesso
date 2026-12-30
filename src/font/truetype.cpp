#include "tables.h"
#include <cmath>
#include <utility>

namespace gesso::font {

// Fonts that are not damaged stay far below these.
static constexpr int max_depth = 8;
static constexpr std::size_t max_points = 100000;

Bytes TrueTypeOutlines::data(int glyph) const {
    if (glyph < 0 || glyph >= glyphs_) return {};
    std::size_t i = static_cast<std::size_t>(glyph), from, to;
    if (long_) { from = loca_.u32(4 * i); to = loca_.u32(4 * i + 4); }
    else { from = 2 * static_cast<std::size_t>(loca_.u16(2 * i)); to = 2 * static_cast<std::size_t>(loca_.u16(2 * i + 2)); }
    return to > from ? glyf_.part(from, to - from) : Bytes{};
}

// ---- variations ----

namespace {

// Which points of a glyph change: numbers that ascend, packed.
struct Points {
    bool all = true;
    std::vector<std::size_t> some = {};
};
Points read_points(Bytes d, std::size_t &at) {
    std::size_t n = static_cast<std::size_t>(d.u8(at++));
    if (!n) return {};
    if (n & 0x80) n = (n & 0x7f) << 8 | static_cast<std::size_t>(d.u8(at++));
    std::vector<std::size_t> points;
    for (std::size_t point = 0; points.size() < n && at < d.size;) {
        const int control = d.u8(at++), bytes = control & 0x80 ? 2 : 1;
        for (int k = control & 0x7f; k >= 0 && points.size() < n; k--, at += static_cast<std::size_t>(bytes))
            points.push_back(point += d.number(at, static_cast<std::size_t>(bytes)));
    }
    return {false, std::move(points)};
}

std::vector<float> read_changes(Bytes d, std::size_t &at, std::size_t n) {
    std::vector<float> all;
    while (all.size() < n && at < d.size) {
        const int control = d.u8(at++), kind = control >> 6; // bytes, words, zeros or long words
        for (int k = control & 0x3f; k >= 0 && all.size() < n; k--) {
            all.push_back(static_cast<float>(kind == 0 ? d.i8(at) : kind == 1 ? d.i16(at) : kind == 2 ? 0 : static_cast<std::int32_t>(d.u32(at))));
            at += kind == 0 ? 1 : kind == 1 ? 2 : kind == 2 ? 0 : 4;
        }
    }
    all.resize(n);
    return all;
}

// A point without a change of its own moves with the two points around it in the contour.
float between(float v, float a, float b, float change_a, float change_b) {
    if (a == b) return change_a == change_b ? change_a : 0;
    if (a > b) std::swap(a, b), std::swap(change_a, change_b);
    if (v <= a) return change_a;
    if (v >= b) return change_b;
    return change_a + (change_b - change_a) * (v - a) / (b - a);
}

} // namespace

// How n points of a glyph move, and then those at its left and right edge; two more are for vertical text.
// Without points, they are parts of the glyph, which do not follow each other.
std::vector<Vec2> TrueTypeOutlines::changes(int glyph, std::size_t n, const Point *points) const {
    std::vector<Vec2> sum(n + 4);
    if (place_.empty() || glyph < 0 || glyph >= gvar_.u16(12)) return sum;
    const std::size_t g = static_cast<std::size_t>(glyph), axes = static_cast<std::size_t>(gvar_.u16(4)), wide = gvar_.u16(14) & 1 ? 4 : 2, unit = wide == 4 ? 1 : 2;
    const std::size_t from = unit * gvar_.number(20 + wide * g, wide), to = unit * gvar_.number(20 + wide * (g + 1), wide);
    if (to <= from) return sum;
    Bytes d = gvar_.from(gvar_.u32(16)).part(from, to - from), shared_peaks = gvar_.from(gvar_.u32(8)), packed = d.follow(2);
    const int count = d.u16(0) & 0xfff;
    std::size_t start = 0, at = 4;
    Points shared;
    if (d.u16(0) & 0x8000) shared = read_points(packed, start);
    for (int t = 0; t < count && at < d.size; t++) {
        const std::size_t size = static_cast<std::size_t>(d.u16(at));
        const int flags = d.u16(at + 2);
        at += 4;
        Bytes peak = shared_peaks.from(2 * axes * static_cast<std::size_t>(flags & 0xfff)), least, most;
        if (flags & 0x8000) peak = d.from(at), at += 2 * axes;
        if (flags & 0x4000) least = d.from(at), most = d.from(at + 2 * axes), at += 4 * axes;
        float factor = 1;
        for (std::size_t a = 0; a < axes && factor != 0; a++) {
            auto fraction = [&](Bytes b) { return static_cast<float>(b.i16(2 * a)) / 16384; };
            const float p = fraction(peak), v = coordinate(place_, a);
            if (p == 0 || v == p) continue;
            float low = std::min(p, 0.0f), high = std::max(p, 0.0f);
            if (flags & 0x4000) {
                low = fraction(least), high = fraction(most);
                if (low > p || p > high || (low < 0 && high > 0)) continue;
            }
            if (v <= low || v >= high) factor = 0;
            else factor *= v < p ? (v - low) / (p - low) : (high - v) / (high - p);
        }
        Bytes own = packed.part(start, size);
        start += size;
        if (factor == 0) continue;
        std::size_t here = 0;
        const Points which = flags & 0x2000 ? read_points(own, here) : shared;
        const std::size_t changed = which.all ? n + 4 : which.some.size();
        const std::vector<float> x = read_changes(own, here, changed), y = read_changes(own, here, changed);
        if (which.all) {
            for (std::size_t i = 0; i < changed; i++) sum[i] = sum[i] + Vec2{x[i], y[i]} * factor;
            continue;
        }
        std::vector<Vec2> change(n + 4);
        std::vector<char> known(n + 4);
        for (std::size_t i = 0; i < changed; i++)
            if (std::size_t p = which.some[i]; p < n + 4) change[p] = change[p] + Vec2{x[i], y[i]}, known[p] = true;
        for (std::size_t first = 0, last; points && first < n; first = last + 1) {
            for (last = first; last + 1 < n && !points[last].last; last++) {}
            std::size_t one = first;
            while (one <= last && !known[one]) one++;
            if (one > last) continue; // nothing in this contour changes
            for (std::size_t a = one;;) { // from each known point to the next one
                auto after = [&](std::size_t i) { return i == last ? first : i + 1; };
                std::size_t b = after(a);
                while (!known[b]) b = after(b);
                for (std::size_t i = after(a); i != b; i = after(i))
                    change[i] = {between(points[i].x, points[a].x, points[b].x, change[a].x, change[b].x), between(points[i].y, points[a].y, points[b].y, change[a].y, change[b].y)};
                if ((a = b) == one) break;
            }
        }
        for (std::size_t i = 0; i < n + 4; i++) sum[i] = sum[i] + change[i] * factor;
    }
    return sum;
}

// ---- outlines ----

// Appends the points of a glyph.
void TrueTypeOutlines::collect(int glyph, int depth, std::vector<Point> &points, Edges &edges) const {
    if (glyph < 0 || glyph >= glyphs_ || depth > max_depth || points.size() > max_points) return;
    Bytes d = data(glyph);
    std::size_t metric = static_cast<std::size_t>(glyph), full = static_cast<std::size_t>(metrics_);
    int bearing = hmtx_.i16(metric < full ? 4 * metric + 2 : 4 * full + 2 * (metric - full));
    edges.left = static_cast<float>(d ? d.i16(2) - bearing : 0);
    edges.right = edges.left + static_cast<float>(full ? hmtx_.u16(4 * std::min(metric, full - 1)) : 0);
    const int contours = d.i16(0);
    if (contours < 0) return collect_parts(d, glyph, depth, points, edges);
    const std::size_t first = points.size();
    collect_simple(d, contours, points);
    if (place_.empty()) return;
    const std::size_t n = points.size() - first;
    const std::vector<Vec2> change = changes(glyph, n, points.data() + first);
    for (std::size_t i = 0; i < n; i++) points[first + i].x += change[i].x, points[first + i].y += change[i].y;
    edges.left += change[n].x, edges.right += change[n + 1].x;
}

float TrueTypeOutlines::advance(int glyph) const {
    std::vector<Point> points;
    Edges edges;
    collect(glyph, 0, points, edges);
    return edges.right - edges.left;
}

void TrueTypeOutlines::collect_simple(Bytes d, int contours, std::vector<Point> &points) const {
    if (!contours) return;
    std::size_t at = 10 + 2 * static_cast<std::size_t>(contours), first = points.size();
    std::size_t n = static_cast<std::size_t>(d.u16(at - 2)) + 1;
    at += 2 + static_cast<std::size_t>(d.u16(at)); // skips the instructions
    if (at >= d.size) return;
    std::vector<std::uint8_t> flags;
    while (flags.size() < n) {
        std::uint8_t flag = static_cast<std::uint8_t>(d.u8(at++));
        int times = flag & 8 ? d.u8(at++) + 1 : 1;
        for (; times && flags.size() < n; times--) flags.push_back(flag);
    }
    points.resize(first + n);
    int v = 0;
    // One byte, whose sign is a flag, or two bytes, or the same as before.
    auto next = [&](int flag, int small, int same) {
        if (flag & small) v += flag & same ? d.u8(at) : -d.u8(at);
        else if (!(flag & same)) v += d.i16(at);
        at += flag & small ? 1 : flag & same ? 0 : 2;
        return static_cast<float>(v);
    };
    for (std::size_t i = 0; i < n; i++) points[first + i] = {next(flags[i], 2, 16), 0, (flags[i] & 1) != 0, false};
    v = 0;
    for (std::size_t i = 0; i < n; i++) points[first + i].y = next(flags[i], 4, 32);
    for (std::size_t i = 0; i < static_cast<std::size_t>(contours); i++) {
        std::size_t last = static_cast<std::size_t>(d.u16(10 + 2 * i));
        if (last < n) points[first + last].last = true;
    }
    points.back().last = true;
}

// A glyph that is put together from others, such as a letter and an accent.
void TrueTypeOutlines::collect_parts(Bytes d, int glyph, int depth, std::vector<Point> &points, Edges &edges) const {
    std::size_t at = 10, base = points.size(), number = 0;
    std::vector<Vec2> change;
    if (!place_.empty()) {
        std::size_t n = 0;
        for (int flags = 0x20; flags & 0x20 && at < d.size; n++) {
            flags = d.u16(at);
            at += (flags & 1 ? 8u : 6u) + (flags & 0x08 ? 2u : flags & 0x40 ? 4u : flags & 0x80 ? 8u : 0u);
        }
        at = 10;
        change = changes(glyph, n, nullptr);
        edges.left += change[n].x, edges.right += change[n + 1].x;
    }
    for (int flags = 0x20; flags & 0x20 && at < d.size; number++) { // 0x20: more parts follow
        flags = d.u16(at);
        int part = d.u16(at + 2), x, y;
        at += 4;
        if (flags & 1) {
            x = flags & 2 ? d.i16(at) : d.u16(at);
            y = flags & 2 ? d.i16(at + 2) : d.u16(at + 2);
            at += 4;
        } else {
            x = flags & 2 ? d.i8(at) : d.u8(at);
            y = flags & 2 ? d.i8(at + 1) : d.u8(at + 1);
            at += 2;
        }
        auto fraction = [&] { at += 2; return static_cast<float>(d.i16(at - 2)) / 16384; };
        Affine m;
        if (flags & 0x08) m.a = m.d = fraction();
        else if (flags & 0x40) { m.a = fraction(); m.d = fraction(); }
        else if (flags & 0x80) { m.a = fraction(); m.b = fraction(); m.c = fraction(); m.d = fraction(); }

        std::size_t first = points.size();
        Edges part_edges;
        collect(part, depth + 1, points, part_edges);
        if (flags & 0x200) edges = part_edges; // the whole glyph has the metrics of this part
        Vec2 by = {static_cast<float>(x), static_cast<float>(y)};
        if (number < change.size()) by = by + change[number];
        if (!(flags & 2)) { // x and y are points that must meet
            std::size_t p = base + static_cast<std::size_t>(x), q = first + static_cast<std::size_t>(y);
            by = {};
            if (p < first && q < points.size()) by = Vec2{points[p].x, points[p].y} - m * Vec2{points[q].x, points[q].y};
        } else if (flags & 0x800) by = {by.x * std::hypot(m.a, m.b), by.y * std::hypot(m.c, m.d)}; // the offset is scaled too
        m.e = by.x;
        m.f = by.y;
        for (std::size_t i = first; i < points.size(); i++) {
            Vec2 p = m * Vec2{points[i].x, points[i].y};
            points[i].x = p.x;
            points[i].y = p.y;
        }
    }
}

void TrueTypeOutlines::add(int glyph, const Affine &to, Path &path) const {
    std::vector<Point> points;
    Edges edges;
    collect(glyph, 0, points, edges);
    Affine m = to * Affine::translate({-edges.left, 0});
    for (std::size_t first = 0, last; first < points.size(); first = last + 1) {
        for (last = first; !points[last].last; last++) {}
        std::size_t n = last - first + 1;
        if (n < 2) continue; // only an anchor for other glyphs
        auto at = [&](std::size_t i) { const Point &p = points[first + i % n]; return Vec2{p.x, p.y}; };
        auto on = [&](std::size_t i) { return points[first + i % n].on; };
        // Between two points that are not on the curve, there is one on it in the middle.
        std::size_t begin = on(0) ? 0 : n - 1;
        Vec2 start = on(begin) ? at(begin) : (at(0) + at(n - 1)) * 0.5f;
        path.move_to(m * start);
        for (std::size_t k = 1; k <= n; k++) {
            std::size_t i = begin + k;
            if (on(i)) {
                if (k < n) path.line_to(m * at(i));
                continue;
            }
            Vec2 end = k == n ? start : on(i + 1) ? at(i + 1) : (at(i) + at(i + 1)) * 0.5f;
            path.quad_to(m * at(i), m * end);
            if (k < n && on(i + 1)) k++;
        }
        path.close();
    }
}

} // namespace gesso::font

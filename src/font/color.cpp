#include "color.h"
#include "flatten.h"
#include "formats.h"
#include "gradient.h"
#include "pixels.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <utility>

namespace gesso::font {

static std::size_t offset24(Bytes b, std::size_t at) { return b.number(at, 3); }
static float fixed14(Bytes b, std::size_t at) { return static_cast<float>(b.i16(at)) / 16384; }
static float real(int v) { return static_cast<float>(v); }

// ---- pictures in the font ----

// Which of n sizes to use: the smallest one that is large enough, or else the largest.
template <class Size> static int closest_size(int n, float pixels, Size size) {
    int best = -1;
    for (int i = 0; i < n; i++) {
        if (size(i) <= 0) continue;
        bool enough = real(size(i)) >= pixels;
        if (best < 0 || (enough ? real(size(best)) < pixels || size(i) < size(best) : size(i) > size(best) && real(size(best)) < pixels)) best = i;
    }
    return best;
}

std::optional<ColorGlyphs::Image> ColorGlyphs::find_bitmap(int glyph, float pixels) const {
    const int sizes = std::min(static_cast<int>(std::min(t_.cblc.u32(4), 100u)), 100);
    auto size = [&](int i) { return t_.cblc.from(8 + 48 * static_cast<std::size_t>(i)); };
    auto subtable_of = [&](int i) -> Bytes { // with its first glyph 8 bytes before
        Bytes s = size(i), list = t_.cblc.from(s.u32(0));
        if (glyph < s.u16(40) || glyph > s.u16(42)) return {};
        for (std::size_t k = 0; k < std::min(s.u32(8), 65536u); k++) {
            Bytes entry = list.from(8 * k);
            if (!entry) break;
            if (glyph >= entry.u16(0) && glyph <= entry.u16(2)) return entry;
        }
        return {};
    };
    int best = closest_size(sizes, pixels, [&](int i) { return subtable_of(i) ? size(i).u8(45) : 0; });
    if (best < 0) return {};
    Bytes entry = subtable_of(best), sub = t_.cblc.from(size(best).u32(0)).from(entry.u32(4));
    const int format = sub.u16(0), kind = sub.u16(2);
    const std::size_t index = static_cast<std::size_t>(glyph - entry.u16(0));
    std::size_t start = 0, end = 0;
    if (format == 1) start = sub.u32(8 + 4 * index), end = sub.u32(12 + 4 * index);
    if (format == 3) start = sub.number(8 + 2 * index, 2), end = sub.number(10 + 2 * index, 2);
    if (format == 2) start = sub.u32(8) * index, end = start + sub.u32(8);
    if (format == 4) {
        int i = search(static_cast<int>(std::min(sub.u32(8), 65535u)), static_cast<std::uint32_t>(glyph), [&](int k) { return sub.number(12 + 4 * static_cast<std::size_t>(k), 2); });
        if (i < 0) return {};
        start = sub.number(14 + 4 * static_cast<std::size_t>(i), 2), end = sub.number(18 + 4 * static_cast<std::size_t>(i), 2);
    }
    if (format == 5) {
        int i = search(static_cast<int>(std::min(sub.u32(20), 65535u)), static_cast<std::uint32_t>(glyph), [&](int k) { return sub.number(24 + 2 * static_cast<std::size_t>(k), 2); });
        if (i < 0) return {};
        start = sub.u32(8) * static_cast<std::size_t>(i), end = start + sub.u32(8);
    }
    if (end <= start) return {};
    Bytes data = t_.cbdt.from(sub.u32(4)).part(start, end - start), metrics = data;
    std::size_t header = kind == 17 ? 5 : kind == 18 ? 8 : 0;
    if (kind == 19) metrics = sub.from(12); // the same for all
    else if (!header) return {};
    return Image{data.part(header + 4, data.u32(header)), size(best).u8(45), metrics.i8(2), -metrics.i8(3), false};
}

std::optional<ColorGlyphs::Image> ColorGlyphs::find_sbix(int glyph, float pixels) const {
    auto strike = [&](int i) { return t_.sbix.from(t_.sbix.u32(8 + 4 * static_cast<std::size_t>(i))); };
    auto data = [&](int i, int g) -> Bytes {
        if (g < 0 || g >= glyphs_) return {};
        Bytes s = strike(i);
        std::size_t at = 4 + 4 * static_cast<std::size_t>(g), start = s.u32(at), end = s.u32(at + 4);
        return end > start + 8 ? s.part(start, end - start) : Bytes{};
    };
    int best = closest_size(static_cast<int>(std::min(t_.sbix.u32(4), 100u)), pixels, [&](int i) { return data(i, glyph) ? strike(i).u16(0) : 0; });
    if (best < 0) return {};
    Bytes d = data(best, glyph);
    if (d.u32(4) == 0x64757065) d = data(best, d.u16(8)); // "dupe": that of another glyph
    if (d.size <= 8) return {};
    return Image{d.from(8), strike(best).u16(0), d.i16(0), -d.i16(2), true};
}

// ---- outlines with colors ----

int ColorGlyphs::find_layers(int glyph) const {
    Bytes records = t_.colr.from(t_.colr.u32(4));
    return t_.colr.u32(4) ? search(t_.colr.u16(2), static_cast<std::uint32_t>(glyph), [&](int i) { return records.number(6 * static_cast<std::size_t>(i), 2); }) : -1;
}

Bytes ColorGlyphs::find_paint(int glyph) const {
    if (t_.colr.u16(0) < 1 || !t_.colr.u32(14)) return {};
    Bytes list = t_.colr.from(t_.colr.u32(14));
    int i = search(static_cast<int>(std::min(list.u32(0), 65535u)), static_cast<std::uint32_t>(glyph), [&](int k) { return list.number(4 + 6 * static_cast<std::size_t>(k), 2); });
    return i < 0 ? Bytes{} : list.from(list.u32(6 + 6 * static_cast<std::size_t>(i)));
}

// The rectangle outside of which a glyph is not drawn, if it has one: two of its corners.
bool ColorGlyphs::find_clip(int glyph, Vec2 &a, Vec2 &b) const {
    if (t_.colr.u16(0) < 1 || !t_.colr.u32(22)) return false;
    Bytes clips = t_.colr.from(t_.colr.u32(22));
    std::size_t low = 0, high = std::min(clips.u32(1), 65535u);
    while (low < high) { // the last one that begins before the glyph or with it
        std::size_t middle = (low + high) / 2;
        if (clips.u16(5 + 7 * middle) <= glyph) low = middle + 1;
        else high = middle;
    }
    Bytes c = low ? clips.from(5 + 7 * (low - 1)) : Bytes{};
    if (!c || glyph < c.u16(0) || glyph > c.u16(2)) return false;
    Bytes box = clips.from(offset24(c, 4));
    a = {real(box.i16(1)), real(box.i16(3))}, b = {real(box.i16(5)), real(box.i16(7))};
    return true;
}

namespace {

struct Box { // of pixels
    float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;
    void add(Vec2 p) { left = std::min(left, p.x), top = std::min(top, p.y), right = std::max(right, p.x), bottom = std::max(bottom, p.y); }
    bool empty() const { return !(left < right && top < bottom); }
};

// Colors with alpha multiplied in, from 0 to 1.
struct Tone { float c[3], a; };
Tone tone(std::uint32_t p) {
    auto part = [&](int shift) { return static_cast<float>(p >> shift & 255) / 255; };
    return {{part(0), part(8), part(16)}, part(24)};
}
std::uint32_t pixel(const Tone &t) {
    float a = std::clamp(t.a, 0.0f, 1.0f);
    auto part = [&](float v) { return static_cast<std::uint32_t>(std::clamp(v, 0.0f, a) * 255 + 0.5f); };
    return part(t.c[0]) | part(t.c[1]) << 8 | part(t.c[2]) << 16 | part(a) << 24;
}

float light(const float *c) { return 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2]; }
float range(const float *c) { return std::max({c[0], c[1], c[2]}) - std::min({c[0], c[1], c[2]}); }
void set_light(float *c, float to) {
    float d = to - light(c);
    for (int i = 0; i < 3; i++) c[i] += d;
    float l = light(c), low = std::min({c[0], c[1], c[2]}), high = std::max({c[0], c[1], c[2]});
    for (int i = 0; i < 3; i++) {
        if (low < 0) c[i] = l + (c[i] - l) * l / (l - low);
        if (high > 1) c[i] = l + (c[i] - l) * (1 - l) / (high - l);
    }
}
void set_range(float *c, float to) {
    float low = std::min({c[0], c[1], c[2]}), r = range(c);
    for (int i = 0; i < 3; i++) c[i] = r > 0 ? (c[i] - low) * to / r : 0;
}

// The modes from 13 on, as the W3C defines them: b is behind.
float mix_channel(int mode, float b, float s) {
    auto hard = [](float x, float y) { return y <= 0.5f ? 2 * x * y : 1 - 2 * (1 - x) * (1 - y); };
    switch (mode) {
    case 13: return b + s - b * s; // screen
    case 14: return hard(s, b);    // overlay
    case 15: return std::min(b, s);
    case 16: return std::max(b, s);
    case 17: return b <= 0 ? 0 : s >= 1 ? 1 : std::min(1.0f, b / (1 - s)); // color dodge
    case 18: return b >= 1 ? 1 : s <= 0 ? 0 : 1 - std::min(1.0f, (1 - b) / s);
    case 19: return hard(b, s);
    case 20: { // soft light
        if (s <= 0.5f) return b - (1 - 2 * s) * b * (1 - b);
        float d = b <= 0.25f ? ((16 * b - 12) * b + 4) * b : std::sqrt(b);
        return b + (2 * s - 1) * (d - b);
    }
    case 21: return std::fabs(b - s);
    case 22: return b + s - 2 * b * s;
    default: return b * s;
    }
}

std::uint32_t composite(int mode, std::uint32_t below, std::uint32_t above) {
    if (mode == 3) return above + scale(below, 255 - (above >> 24));
    Tone d = tone(below), s = tone(above), out = {};
    if (mode < 13) { // Porter and Duff
        float fs = 0, fd = 0;
        switch (mode) {
        case 1: fs = 1; break;                    // source
        case 2: fd = 1; break;                    // destination
        case 4: fs = 1 - d.a, fd = 1; break;      // destination over
        case 5: fs = d.a; break;                  // source in
        case 6: fd = s.a; break;                  // destination in
        case 7: fs = 1 - d.a; break;              // source out
        case 8: fd = 1 - s.a; break;              // destination out
        case 9: fs = d.a, fd = 1 - s.a; break;    // source atop
        case 10: fs = 1 - d.a, fd = s.a; break;   // destination atop
        case 11: fs = 1 - d.a, fd = 1 - s.a; break;
        case 12: fs = fd = 1; break;              // plus
        default: break;                           // clear
        }
        for (int i = 0; i < 3; i++) out.c[i] = s.c[i] * fs + d.c[i] * fd;
        out.a = s.a * fs + d.a * fd;
        return pixel(out);
    }
    float b[3], c[3], mixed[3];
    for (int i = 0; i < 3; i++) b[i] = d.a > 0 ? d.c[i] / d.a : 0, c[i] = s.a > 0 ? s.c[i] / s.a : 0;
    if (mode <= 23) for (int i = 0; i < 3; i++) mixed[i] = mix_channel(mode, b[i], c[i]);
    else {
        std::copy_n(mode == 24 || mode == 26 ? c : b, 3, mixed);
        if (mode == 24) set_range(mixed, range(b)); // hue
        if (mode == 25) set_range(mixed, range(c)); // saturation
        set_light(mixed, light(mode == 27 ? c : b));
    }
    for (int i = 0; i < 3; i++) out.c[i] = s.c[i] * (1 - d.a) + d.c[i] * (1 - s.a) + s.a * d.a * mixed[i];
    out.a = s.a + d.a - s.a * d.a;
    return pixel(out);
}

// What fills a shape. Position says for a pixel where in the gradient it is, or nothing.
struct Fill {
    enum class Kind { solid, linear, radial, sweep } kind = Kind::solid;
    std::uint32_t color = 0;
    std::vector<Stop> stops;
    int extend = 0; // 1 repeats, 2 goes back and forth
    float first = 0, last = 1; // where the stops begin and end
    Affine from_pixels;
    Vec2 a, b, c;
    float r0 = 0, r1 = 0; // also the angles of a sweep, in turns
};

} // namespace

// Draws one glyph, or finds out how large it is.
class ColorPainter {
public:
    ColorPainter(const ColorGlyphs &font, Color text) : font_(font), text_(text) {}

    Box box;
    bool measure = true, uses_text = false;
    bool endless = false; // something fills everything
    bool clipped = false; // more than what the glyph's own rectangle lets through
    int width = 0, height = 0;
    using Pixels = std::vector<std::uint32_t>;

    void glyph(int id, const Affine &to, Pixels &pixels, int depth = 0) {
        if (Bytes paint = font_.find_paint(id)) return clip(id, paint, to, pixels, depth);
        int i = font_.find_layers(id);
        if (i < 0) return;
        const Bytes &colr = font_.t_.colr;
        Bytes record = colr.from(colr.u32(4)).from(6 * static_cast<std::size_t>(i)), layers = colr.from(colr.u32(8));
        for (int k = 0; k < record.u16(4) && record.u16(2) + k < colr.u16(12) && budget_-- > 0; k++) {
            Bytes layer = layers.from(4 * static_cast<std::size_t>(record.u16(2) + k));
            Fill f;
            f.color = to_pixel(color(layer.u16(2), 1));
            shape(layer.u16(0), to, pixels, [&](Pixels &on, const Pixels &mask, const Area &area) { fill(on, f, &mask, area); });
        }
    }

private:
    void clip(int id, Bytes paint, const Affine &to, Pixels &pixels, int depth) {
        Vec2 a, b;
        if (!font_.find_clip(id, a, b) || (!measure && !depth && !clipped)) return draw(paint, to, pixels, depth);
        Path edge = Path().move_to(to * a).line_to(to * Vec2{b.x, a.y}).line_to(to * b).line_to(to * Vec2{a.x, b.y}).close();
        if (measure) {
            Box all = std::exchange(box, {}), most;
            const bool endless_before = std::exchange(endless, false);
            draw(paint, to, pixels, depth);
            for (Vec2 p : edge.points()) most.add(p);
            Box inside = {std::max(box.left, most.left), std::max(box.top, most.top), std::min(box.right, most.right), std::min(box.bottom, most.bottom)};
            clipped = endless || inside.left != box.left || inside.top != box.top || inside.right != box.right || inside.bottom != box.bottom; // in the end, of the outermost
            if (endless) inside = most;
            box = all;
            if (!inside.empty()) box.add({inside.left, inside.top}), box.add({inside.right, inside.bottom});
            endless = endless_before;
            return;
        }
        Pixels layer(pixels.size());
        draw(paint, to, layer, depth);
        cover(std::move(edge), pixels, [&](Pixels &on, const Pixels &mask, const Area &) { put(on, layer, mask); });
    }

    // Draws a layer where the mask is.
    static void put(Pixels &on, const Pixels &layer, const Pixels &mask) {
        for (std::size_t i = 0; i < on.size(); i++) if (layer[i]) on[i] = composite(3, on[i], scale(layer[i], mask[i] >> 24));
    }

    Color color(int index, float alpha) {
        if (index == 0xffff) {
            uses_text = true;
            return {text_.r, text_.g, text_.b, text_.a * alpha};
        }
        const Bytes &cpal = font_.t_.cpal;
        if (index >= cpal.u16(2)) return {0, 0, 0, 0};
        Bytes c = cpal.from(cpal.u32(8)).from(4 * static_cast<std::size_t>(cpal.u16(12) + index));
        return {real(c.u8(2)) / 255, real(c.u8(1)) / 255, real(c.u8(0)) / 255, real(c.u8(3)) / 255 * std::clamp(alpha, 0.0f, 1.0f)};
    }

    Area whole() const { return {0, 0, width, height}; }

    // Calls draw with what the outline of a glyph covers.
    template <class Draw> void shape(int id, const Affine &to, Pixels &pixels, Draw draw_in) {
        Path path;
        font_.outline_(id, to, path);
        cover(std::move(path), pixels, draw_in);
    }

    template <class Draw> void cover(Path path, Pixels &pixels, Draw draw_in) {
        Box around;
        for (Vec2 p : path.points()) around.add(p);
        if (around.empty()) return;
        if (measure) {
            box.add({around.left, around.top}), box.add({around.right, around.bottom});
            return;
        }
        auto within = [](float v, int most) { return static_cast<int>(std::clamp(v, 0.0f, real(most))); };
        Area area = {within(std::floor(around.left), width), within(std::floor(around.top), height), within(std::ceil(around.right), width), within(std::ceil(around.bottom), height)};
        if (area.empty()) return;
        Scene scene;
        scene.fill(std::move(path), Color{0, 0, 0, 1});
        gesso::Image mask(width, height);
        if (!renderer_) renderer_ = cpu_renderer();
        renderer_->render(scene, mask);
        draw_in(pixels, mask.pixels, area);
    }

    void draw(Bytes p, const Affine &to, Pixels &pixels, int depth) {
        if (!p || depth > 50 || budget_-- <= 0) return;
        const int format = p.u8(0);
        auto child = [&] { return p.from(offset24(p, 1)); };
        auto inside = [&](const Affine &m) { draw(child(), to * m, pixels, depth + 1); };
        if (format == 1) {
            Bytes list = font_.t_.colr.from(font_.t_.colr.u32(18));
            for (std::uint32_t k = 0, first = p.u32(2); k < static_cast<std::uint32_t>(p.u8(1)); k++)
                if (first < list.u32(0) && k < list.u32(0) - first) draw(list.from(list.u32(4 + 4 * (std::size_t{first} + k))), to, pixels, depth + 1);
        } else if (format >= 2 && format <= 9) {
            endless = true;
            if (Fill f; read_fill(p, to, f) && !measure) fill(pixels, f, nullptr, whole());
        } else if (format == 10) {
            Affine m;
            Bytes inner = child();
            bool plain = false;
            Fill f;
            // Mostly a color or gradient, which can be moved on its own.
            for (int k = 0; k < 10 && read_transform(inner, m); k++) inner = inner.from(offset24(inner, 1));
            plain = inner.u8(0) >= 2 && inner.u8(0) <= 9;
            if (plain && !read_fill(inner, to * m, f)) return;
            if (measure && !plain) { // only for its colors
                Box before = box;
                const bool endless_before = endless;
                draw(child(), to, pixels, depth + 1);
                box = before, endless = endless_before;
            }
            shape(p.u16(4), to, pixels, [&](Pixels &on, const Pixels &mask, const Area &area) {
                if (plain) return fill(on, f, &mask, area);
                Pixels layer(on.size());
                draw(child(), to, layer, depth + 1);
                put(on, layer, mask);
            });
        } else if (format == 11) glyph(p.u16(1), to, pixels, depth + 1);
        else if (format == 32) {
            Bytes above = child(), below = p.from(offset24(p, 5));
            if (measure) { // at most both
                draw(below, to, pixels, depth + 1);
                draw(above, to, pixels, depth + 1);
                return;
            }
            Pixels one(pixels.size()), two(pixels.size());
            draw(below, to, one, depth + 1);
            draw(above, to, two, depth + 1);
            for (std::size_t i = 0; i < pixels.size(); i++) {
                if (!one[i] && !two[i]) continue;
                std::uint32_t mixed = composite(p.u8(4), one[i], two[i]);
                pixels[i] = composite(3, pixels[i], mixed);
            }
        } else if (Affine m; read_transform(p, m)) inside(m);
    }

    // Whether the paint moves another one: then m is multiplied by how.
    static bool read_transform(Bytes p, Affine &m) {
        const int format = p.u8(0) & ~1; // the odd ones can vary, which is not done here
        const float x = fixed14(p, 4), y = fixed14(p, 6), pi = 3.14159265f;
        std::size_t center = 0;
        Affine own;
        if (format == 12) {
            Bytes t = p.from(offset24(p, 4));
            auto v = [&](std::size_t i) { return static_cast<float>(static_cast<std::int32_t>(t.u32(4 * i))) / 65536; };
            own = {v(0), v(1), v(2), v(3), v(4), v(5)};
        } else if (format == 14) own = Affine::translate({real(p.i16(4)), real(p.i16(6))});
        else if (format == 16 || format == 18) own = Affine::scale(x, y), center = format == 18 ? 8 : 0;
        else if (format == 20 || format == 22) own = Affine::scale(x), center = format == 22 ? 6 : 0;
        else if (format == 24 || format == 26) own = Affine::rotate(x * pi), center = format == 26 ? 6 : 0;
        else if (format == 28 || format == 30) own = {1, std::tan(y * pi), -std::tan(x * pi), 1, 0, 0}, center = format == 30 ? 8 : 0;
        else return false;
        if (center) {
            Vec2 c = {real(p.i16(center)), real(p.i16(center + 2))};
            own = Affine::translate(c) * own * Affine::translate(-c);
        }
        m = m * own;
        return true;
    }

    bool read_fill(Bytes p, const Affine &to, Fill &f) {
        const int format = p.u8(0) & ~1;
        if (format == 2) {
            f.color = to_pixel(color(p.u16(1), fixed14(p, 3)));
            return true;
        }
        Bytes line = p.from(offset24(p, 1));
        const std::size_t each = p.u8(0) & 1 ? 10 : 6;
        f.extend = line.u8(0);
        for (int i = 0; i < line.u16(1); i++) {
            Bytes s = line.from(3 + each * static_cast<std::size_t>(i));
            if (!s) break;
            f.stops.push_back({fixed14(s, 0), color(s.u16(2), fixed14(s, 4))});
        }
        if (f.stops.empty()) return false;
        std::stable_sort(f.stops.begin(), f.stops.end(), [](const Stop &a, const Stop &b) { return a.at < b.at; });
        f.first = f.stops.front().at, f.last = f.stops.back().at;
        if (f.last > f.first) for (Stop &s : f.stops) s.at = (s.at - f.first) / (f.last - f.first);
        if (!(std::fabs(to.determinant()) > 1e-12f)) return false;
        f.from_pixels = to.inverse() * Affine::translate({0.5f, 0.5f});
        auto point = [&](std::size_t at) { return Vec2{real(p.i16(at)), real(p.i16(at + 2))}; };
        f.a = point(4);
        if (format == 4) {
            // The colors change from a towards b, along lines in the direction of c.
            f.kind = Fill::Kind::linear;
            Vec2 b = point(8), along = point(12) - f.a, across = {along.y, -along.x};
            float length = dot(across, across), d = dot(b - f.a, across);
            if (length <= 0 || d == 0) return false;
            f.b = across * (1 / d);
        } else if (format == 6) {
            f.kind = Fill::Kind::radial;
            f.r0 = real(p.u16(8)), f.b = point(10), f.r1 = real(p.u16(14));
            if (f.a == f.b && f.r0 == f.r1) return false;
        } else {
            f.kind = Fill::Kind::sweep;
            f.r0 = (fixed14(p, 8) + 1) / 2, f.r1 = (fixed14(p, 10) + 1) / 2;
            if (f.r0 == f.r1 && f.extend) return false;
        }
        return true;
    }

    void fill(Pixels &pixels, const Fill &f, const Pixels *mask, const Area &area) {
        std::optional<Ramp> ramp;
        if (f.kind != Fill::Kind::solid) ramp.emplace(f.stops);
        for (int y = area.top; y < area.bottom; y++)
            for (int x = area.left; x < area.right; x++) {
                const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x);
                const unsigned alpha = mask ? (*mask)[i] >> 24 : 255;
                if (!alpha) continue;
                std::uint32_t c = f.color;
                if (ramp) {
                    float t = 0;
                    if (!position(f, f.from_pixels * Vec2{real(x), real(y)}, t)) continue;
                    if (f.last > f.first) t = (t - f.first) / (f.last - f.first);
                    else if (f.extend) continue;
                    else t = t < f.first ? -1.0f : 2.0f; // both colors meet
                    if (f.extend == 1) t -= std::floor(t);
                    if (f.extend == 2) t = std::fabs(t - 2 * std::floor(t / 2 + 0.5f));
                    c = t < 0 ? to_pixel(f.stops.front().color) : t > 1 ? to_pixel(f.stops.back().color) : (*ramp)(t);
                }
                c = scale(c, alpha);
                pixels[i] = c + scale(pixels[i], 255 - (c >> 24));
            }
    }

    static bool position(const Fill &f, Vec2 p, float &t) {
        if (f.kind == Fill::Kind::linear) t = dot(p - f.a, f.b);
        else if (f.kind == Fill::Kind::sweep) {
            float turn = std::atan2(p.y - f.a.y, p.x - f.a.x) / 6.28318531f;
            if (turn < 0) turn += 1;
            float length = f.r1 - f.r0;
            t = length != 0 ? (turn - f.r0) / length : turn < f.r0 ? -1.0f : 2.0f;
        } else {
            // The largest t for which the point is on the circle around a + t (b - a) with the
            // radius r0 + t (r1 - r0), if that is not negative.
            Vec2 d = f.b - f.a, q = p - f.a;
            float dr = f.r1 - f.r0, a = dot(d, d) - dr * dr, b = dot(q, d) + f.r0 * dr, c = dot(q, q) - f.r0 * f.r0;
            float one, two;
            if (std::fabs(a) < 1e-6f * std::max(1.0f, dr * dr)) {
                if (b == 0) return false;
                one = two = c / (2 * b);
            } else {
                float root = b * b - a * c;
                if (root < 0) return false;
                root = std::sqrt(root);
                one = (b + root) / a, two = (b - root) / a;
                if (one < two) std::swap(one, two);
            }
            if (f.r0 + one * dr >= 0) t = one;
            else if (f.r0 + two * dr >= 0) t = two;
            else return false;
        }
        return true;
    }

    const ColorGlyphs &font_;
    Color text_;
    int budget_ = 5000; // damaged files can go on for very long
    std::unique_ptr<Renderer> renderer_;
};

std::optional<ColorPicture> ColorGlyphs::draw(int glyph, float pixels, Color text, bool &uses_text) const {
    std::vector<std::uint32_t> none;
    ColorPainter sizes(*this, text);
    Affine to = Affine::scale(1 / units_, -1 / units_);
    sizes.glyph(glyph, to, none);
    uses_text = sizes.uses_text;
    Box box = sizes.box;
    if (sizes.endless) box.add({0, -1}), box.add({1, 0}); // that is a mistake in the font
    if (box.empty()) return {};
    box.left = std::max(box.left, -4.0f), box.top = std::max(box.top, -4.0f), box.right = std::min(box.right, 4.0f), box.bottom = std::min(box.bottom, 4.0f);
    if (box.empty()) return {};
    pixels = std::min(pixels, 2000 / std::max(box.right - box.left, box.bottom - box.top));
    // With a border, so that the edges are smooth when the picture is made smaller.
    int left = static_cast<int>(std::floor(box.left * pixels)) - 1, top = static_cast<int>(std::floor(box.top * pixels)) - 1;
    int width = static_cast<int>(std::ceil(box.right * pixels)) + 1 - left, height = static_cast<int>(std::ceil(box.bottom * pixels)) + 1 - top;
    ColorPainter painter(*this, text);
    painter.measure = false, painter.clipped = sizes.clipped, painter.width = width, painter.height = height;
    gesso::Image image(width, height);
    painter.glyph(glyph, Affine::translate({real(-left), real(-top)}) * Affine::scale(pixels) * to, image.pixels);
    return ColorPicture{Picture(std::move(image)), Vec2{real(left), real(top)} * (1 / pixels), Vec2{real(width), real(height)} * (1 / pixels)};
}

// ---- all of them ----

bool ColorGlyphs::has(int glyph) const {
    return (t_.colr && (find_paint(glyph) || find_layers(glyph) >= 0)) || (t_.cblc && find_bitmap(glyph, 100)) || (t_.sbix && find_sbix(glyph, 100));
}

std::optional<ColorPicture> ColorGlyphs::find(int glyph, float pixels, Color text) const {
    if (!(pixels > 0)) return {};
    const bool drawn = t_.colr && (find_paint(glyph) || find_layers(glyph) >= 0);
    std::optional<Image> file;
    int size = 16;
    if (drawn) { // in some sizes, for the others are quickly made from them
        while (real(size) < pixels && size < 1024) size = size & (size - 1) ? size / 3 * 4 : size / 2 * 3;
    } else {
        if (t_.cblc) file = find_bitmap(glyph, pixels);
        if (!file && t_.sbix) file = find_sbix(glyph, pixels);
        if (!file || file->ppem <= 0) return {};
        size = file->ppem;
    }
    text.a = 1; // the whole picture gets that
    std::lock_guard lock(mutex_);
    auto uses = uses_text_.find(glyph);
    std::uint32_t color = uses != uses_text_.end() && uses->second ? to_pixel(text) : 0;
    if (auto known = made_.find({glyph, size, color}); known != made_.end() && (uses != uses_text_.end() || !drawn)) return known->second;
    std::optional<ColorPicture> made;
    if (drawn) {
        bool uses_text = false;
        made = draw(glyph, real(size), text, uses_text);
        uses_text_[glyph] = uses_text;
        color = uses_text ? to_pixel(text) : 0;
    } else {
        try {
            std::vector<std::uint8_t> bytes(file->file.data, file->file.data + file->file.size);
            gesso::Image image = is_jpeg(bytes) ? decode_jpeg(bytes) : decode_png(bytes);
            float k = 1 / real(size);
            Vec2 pixels_of = {real(image.width), real(image.height)};
            Vec2 corner = {real(file->x), real(file->y) - (file->from_below ? pixels_of.y : 0)};
            made = ColorPicture{Picture(std::move(image)), corner * k, pixels_of * k};
        } catch (const std::runtime_error &) { // damaged
        }
    }
    if (pixels_made_ > 16u << 20) made_.clear(), pixels_made_ = 0;
    if (made) pixels_made_ += made->picture.image().pixels.size();
    made_[{glyph, size, color}] = made;
    return made;
}

} // namespace gesso::font

#include "gradient.h"
#include <algorithm>
#include <cmath>

namespace gesso {

// With the alpha multiplied in, so that transparent stops do not add their color.
static std::uint32_t mix(const Stop &a, const Stop &b, float t) {
    float v = (t - a.at) / (b.at - a.at), u = 1 - v, alpha = a.color.a * u + b.color.a * v;
    if (!(alpha > 0)) return 0;
    float ka = a.color.a * u / alpha, kb = b.color.a * v / alpha;
    return to_pixel({a.color.r * ka + b.color.r * kb, a.color.g * ka + b.color.g * kb,
                     a.color.b * ka + b.color.b * kb, alpha});
}

Ramp::Ramp(const std::vector<Stop> &stops) {
    std::size_t next = 0; // the first stop after t
    for (std::size_t i = 0; i < colors_.size(); i++) {
        float t = static_cast<float>(i) / static_cast<float>(size - 1);
        while (next < stops.size() && stops[next].at <= t) next++;
        if (stops.empty()) colors_[i] = 0;
        else if (next == 0) colors_[i] = to_pixel(stops.front().color);
        else if (next == stops.size()) colors_[i] = to_pixel(stops.back().color);
        else colors_[i] = mix(stops[next - 1], stops[next], t);
        opaque_ = opaque_ && colors_[i] >> 24 == 255;
    }
}

static Shading solid(std::uint32_t color) { return {.kind = Shading::Kind::solid, .color = color}; }
static Shading last_color(const std::vector<Stop> &stops) { return solid(stops.empty() ? 0 : to_pixel(stops.back().color)); }

static Shading shade_picture(const PicturePaint &paint, const Affine &transform) {
    Vec2 pixels = paint.picture.size();
    unsigned alpha = to_pixel({0, 0, 0, paint.alpha}) >> 24;
    if (!alpha || paint.size.x == 0 || paint.size.y == 0 || pixels.x == 0 || pixels.y == 0) return solid(0);
    Affine m = Affine::scale(pixels.x / paint.size.x, pixels.y / paint.size.y) * Affine::translate(-paint.corner) *
               transform.inverse() * Affine::translate({0.5f, 0.5f});
    // The pixels of the image between two of the canvas: with two or more, some would be left out.
    float step = std::max(std::hypot(m.a, m.b), std::hypot(m.c, m.d));
    int level = 0;
    for (; step >= 2 && level + 1 < paint.picture.levels(); step /= 2) level++;
    m = Affine::translate({-0.5f, -0.5f}) * Affine::scale(std::ldexp(1.0f, -level)) * m;
    for (float v : {m.a, m.b, m.c, m.d})
        if (!(std::fabs(v) < 4000)) return solid(0); // it is smaller than anything that can be seen
    if (!(std::fabs(m.e) < 1e9f && std::fabs(m.f) < 1e9f)) return solid(0);
    return {.kind = Shading::Kind::picture, .map = m, .image = &paint.picture.level(level),
            .image_id = paint.picture.id() * 64 + static_cast<std::uint64_t>(level), .alpha = alpha, .opaque = paint.picture.opaque()};
}

Shading shade(const Scene::Draw &draw) {
    if (auto *picture = std::get_if<PicturePaint>(&draw.paint)) return shade_picture(*picture, draw.transform);
    if (auto *color = std::get_if<Color>(&draw.paint)) return solid(to_pixel(*color));
    if (auto *g = std::get_if<LinearGradient>(&draw.paint)) {
        Vec2 d = g->to - g->from;
        float square = dot(d, d);
        if (!(square > 0)) return last_color(g->stops);
        // 0 at from and 1 at to; it is linear in the pixel coordinates too.
        Affine inverse = draw.transform.inverse();
        float dx = dot({inverse.a, inverse.b}, d) / square, dy = dot({inverse.c, inverse.d}, d) / square;
        float origin = dot(inverse * Vec2{0.5f, 0.5f} - g->from, d) / square;
        return {.kind = Shading::Kind::linear, .map = {dx, 0, dy, 0, origin, 0}, .stops = &g->stops};
    }
    const RadialGradient &g = std::get<RadialGradient>(draw.paint);
    if (!(g.radius > 0)) return last_color(g.stops);
    // Maps the circle to the unit circle.
    Affine m = Affine::scale(1 / g.radius) * Affine::translate(-g.center) * draw.transform.inverse() *
               Affine::translate({0.5f, 0.5f});
    return {.kind = Shading::Kind::radial, .map = m, .stops = &g.stops};
}

} // namespace gesso

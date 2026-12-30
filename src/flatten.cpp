#include "flatten.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace gesso {

void Polylines::clear() {
    points.clear();
    smooth.clear();
    contours.clear();
}

void Polylines::add(Vec2 p, bool is_smooth) {
    points.push_back(p);
    smooth.push_back(is_smooth);
}

void Polylines::end_contour(bool closed) {
    std::size_t begin = contours.empty() ? 0 : contours.back().end;
    if (points.size() > begin) contours.push_back({begin, points.size(), closed});
}

static float length(Vec2 v) { return std::sqrt(dot(v, v)); }

// n lines are off by at most |second derivative| / (8 n^2).
static int segments(float second_derivative, float tolerance) {
    float n = std::ceil(std::sqrt(second_derivative / (8 * tolerance)));
    if (!(n < 4096)) return 4096;
    return n < 1 ? 1 : static_cast<int>(n);
}

void flatten(const Path &path, const Affine &transform, float tolerance, Polylines &out) {
    const Vec2 *next = path.points().data();
    Vec2 start, at; // of the contour, and where the last verb ended
    bool open = false;
    for (Path::Verb verb : path.verbs()) {
        if (verb == Path::Verb::move) {
            if (open) out.end_contour(false);
            start = at = transform * *next++;
            out.add(at);
            open = true;
            continue;
        }
        if (verb == Path::Verb::close) {
            out.end_contour(true);
            at = start;
            open = false;
            continue;
        }
        if (!open) out.add(at);
        open = true;
        if (verb == Path::Verb::line) {
            at = transform * *next++;
        } else if (verb == Path::Verb::quad) {
            Vec2 a = at, b = transform * next[0], c = transform * next[1];
            int n = segments(2 * length(a - b * 2 + c), tolerance);
            for (int i = 1; i < n; i++) {
                float t = static_cast<float>(i) / static_cast<float>(n), u = 1 - t;
                out.add(a * (u * u) + b * (2 * u * t) + c * (t * t), true);
            }
            at = c;
            next += 2;
        } else {
            Vec2 a = at, b = transform * next[0], c = transform * next[1], d = transform * next[2];
            int n = segments(6 * std::fmax(length(a - b * 2 + c), length(b - c * 2 + d)), tolerance);
            for (int i = 1; i < n; i++) {
                float t = static_cast<float>(i) / static_cast<float>(n), u = 1 - t;
                out.add(a * (u * u * u) + b * (3 * u * u * t) + c * (3 * u * t * t) + d * (t * t * t), true);
            }
            at = d;
            next += 3;
        }
        out.add(at);
    }
    if (open) out.end_contour(false);
}

// Cuts off what is not on the inner side of a horizontal or vertical line. Where a
// contour leaves and comes back, it now goes straight along the line, which changes
// no winding number on the inner side. Memory is only that.
template <class Inside> static void cut(Polylines &polygon, Polylines &memory, float Vec2::*axis, float border, Inside inside) {
    if (std::all_of(polygon.points.begin(), polygon.points.end(), inside)) return;
    float Vec2::*other = axis == &Vec2::x ? &Vec2::y : &Vec2::x;
    memory.clear();
    for (const Polylines::Contour &c : polygon.contours) {
        Vec2 last = polygon.points[c.end - 1];
        for (std::size_t i = c.begin; i < c.end; i++) {
            Vec2 p = polygon.points[i];
            if (inside(last) != inside(p)) {
                double from = last.*axis, to = p.*axis, start = last.*other, end = p.*other;
                Vec2 crossing;
                crossing.*axis = border;
                crossing.*other = static_cast<float>(start + (end - start) * ((border - from) / (to - from)));
                memory.add(crossing);
            }
            if (inside(p)) memory.add(p);
            last = p;
        }
        memory.end_contour(true);
    }
    std::swap(polygon, memory);
}

static void cut(Polylines &polygon, Polylines &memory, const Rect &to) {
    Vec2 low = to.corner, high = low + to.size;
    cut(polygon, memory, &Vec2::x, low.x, [=](Vec2 p) { return p.x >= low.x; });
    cut(polygon, memory, &Vec2::x, high.x, [=](Vec2 p) { return p.x <= high.x; });
    cut(polygon, memory, &Vec2::y, low.y, [=](Vec2 p) { return p.y >= low.y; });
    cut(polygon, memory, &Vec2::y, high.y, [=](Vec2 p) { return p.y <= high.y; });
}

bool outline(const Scene::Draw &draw, Polylines &lines, Polylines &polygon) {
    constexpr float tolerance = 0.05f; // of curves, in pixels
    polygon.clear();
    const Affine &m = draw.transform;
    float det = m.determinant();
    if (det == 0 || !std::isfinite(det)) return false;
    if (draw.stroke) {
        // Strokes are transformed as a whole, so that their width is too.
        float size = std::sqrt(m.a * m.a + m.b * m.b + m.c * m.c + m.d * m.d);
        lines.clear();
        flatten(draw.path, {}, tolerance / size, lines);
        if (draw.stroke->dashes.empty()) outline_stroke(lines, *draw.stroke, tolerance / size, polygon);
        else {
            Polylines dashes;
            cut_into_dashes(lines, *draw.stroke, tolerance / size, dashes);
            outline_stroke(dashes, *draw.stroke, tolerance / size, polygon);
        }
        for (Vec2 &p : polygon.points) p = m * p;
    } else if (draw.text) {
        for (const Glyph &glyph : draw.text->glyphs) flatten(draw.text->font.outline(glyph, draw.text->size), m, tolerance, polygon);
    } else flatten(draw.path, m, tolerance, polygon);
    for (Vec2 p : polygon.points)
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) return false;
    if (draw.clip) cut(polygon, lines, *draw.clip);
    return !polygon.points.empty();
}

} // namespace gesso

// From paths to straight lines, for every backend.
#pragma once
#include "gesso.h"

namespace gesso {

struct Area { // in pixels
    int left, top, right, bottom;
    bool empty() const { return left >= right || top >= bottom; }
    int width() const { return right - left; }
    int height() const { return bottom - top; }
    Area grown(int by) const { return {left - by, top - by, right + by, bottom + by}; }
};
inline Area intersect(const Area &a, const Area &b) {
    return {a.left > b.left ? a.left : b.left, a.top > b.top ? a.top : b.top, a.right < b.right ? a.right : b.right,
            a.bottom < b.bottom ? a.bottom : b.bottom};
}
inline int divide_down(int a, int b) { return a >= 0 ? a / b : -((b - 1 - a) / b); } // b is positive
inline int divide_up(int a, int b) { return divide_down(a + b - 1, b); }

struct Polylines {
    struct Contour {
        std::size_t begin, end; // of its points
        bool closed;
    };
    std::vector<Vec2> points;
    std::vector<std::uint8_t> smooth; // for each point, whether it is inside a curve
    std::vector<Contour> contours;

    void clear();
    void add(Vec2 p, bool is_smooth = false);
    void end_contour(bool closed); // with the points since the last one
};

// Adds the path to out, with lines that are at most this far from its curves.
void flatten(const Path &path, const Affine &transform, float tolerance, Polylines &out);

// Adds the outline of a stroke along the lines to out, to be filled with the
// nonzero rule.
void outline_stroke(const Polylines &lines, const Stroke &stroke, float tolerance, Polylines &out);

// Adds the dashes of the stroke along the lines to out, or the lines as they are if it has none.
void cut_into_dashes(const Polylines &lines, const Stroke &stroke, float tolerance, Polylines &out);

// Makes the polygon that a draw fills, in pixels; false if there is nothing to draw.
// Lines is only memory to use again.
bool outline(const Scene::Draw &draw, Polylines &lines, Polylines &polygon);

} // namespace gesso

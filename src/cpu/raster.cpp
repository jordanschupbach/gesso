#include "cpu/raster.h"
#include <algorithm>
#include <utility>

namespace gesso::cpu {

void Rasterizer::begin(int width, int height) {
    if (width != width_ || height != height_) {
        width_ = width, height_ = height;
        starting_.assign(static_cast<std::size_t>(height), -1);
        // An edge at the right border changes the two entries after the last pixel.
        change_.assign(static_cast<std::size_t>(width) + 2, 0);
        touched_.assign(static_cast<std::size_t>(width + 1) / 64 + 1, 0);
    }
    top_ = height, bottom_ = 0;
}

void Rasterizer::line(Vec2 a, Vec2 b) {
    float sign = 1;
    if (a.y > b.y) std::swap(a, b), sign = -1;
    if (a.y == b.y || b.y <= 0 || a.y >= static_cast<float>(height_)) return;
    double x0 = a.x, y0 = a.y, x1 = b.x, y1 = b.y, slope = (x1 - x0) / (y1 - y0);
    if (y0 < 0) x0 -= y0 * slope, y0 = 0;
    if (y1 > height_) x1 -= (y1 - height_) * slope, y1 = height_;
    clip_x(x0, y0, x1, y1, sign);
}

void Rasterizer::lines(const Polylines &polygon, Vec2 origin) {
    for (const Polylines::Contour &c : polygon.contours) {
        Vec2 last = polygon.points[c.end - 1] - origin;
        for (std::size_t i = c.begin; i < c.end; i++) {
            Vec2 p = polygon.points[i] - origin;
            line(last, p);
            last = p;
        }
    }
}

// What is left of the canvas still covers everything to its right, so it moves
// to the border. What is right of the canvas does nothing.
void Rasterizer::clip_x(double x0, double y0, double x1, double y1, float sign) {
    for (double border : {0.0, static_cast<double>(width_)})
        if (std::min(x0, x1) < border && std::max(x0, x1) > border) {
            double y = std::clamp(y0 + (border - x0) * (y1 - y0) / (x1 - x0), y0, y1);
            clip_x(x0, y0, border, y, sign);
            clip_x(border, y, x1, y1, sign);
            return;
        }
    if (std::max(x0, x1) <= 0) add_edge(0, y0, 0, y1, sign);
    else if (std::min(x0, x1) < width_) add_edge(x0, y0, x1, y1, sign);
}

void Rasterizer::add_edge(double x0, double y0, double x1, double y1, float sign) {
    Edge e = {static_cast<float>(x0), static_cast<float>(y0), static_cast<float>(x1), static_cast<float>(y1),
              0, sign, -1};
    if (!(e.y0 < e.y1)) return;
    e.slope = (e.x1 - e.x0) / (e.y1 - e.y0);
    int row = static_cast<int>(e.y0);
    if (row >= height_) return;
    e.next = std::exchange(starting_[static_cast<std::size_t>(row)], static_cast<int>(edges_.size()));
    edges_.push_back(e);
    top_ = std::min(top_, row);
    bottom_ = std::max(bottom_, std::min(height_, static_cast<int>(e.y1) + 1));
}

void Rasterizer::accumulate_row(int y) {
    for (int i = std::exchange(starting_[static_cast<std::size_t>(y)], -1); i >= 0;
         i = edges_[static_cast<std::size_t>(i)].next)
        active_.push_back(i);
    first_word_ = static_cast<int>(touched_.size()), last_word_ = -1;
    float above = static_cast<float>(y), below = above + 1;
    std::size_t kept = 0;
    for (int i : active_) {
        const Edge &e = edges_[static_cast<std::size_t>(i)];
        float low = std::min(e.x0, e.x1), high = std::max(e.x0, e.x1); // rounding must not lead outside
        float y0 = above, x0, y1 = below, x1;
        if (e.y0 >= above) y0 = e.y0, x0 = e.x0;
        else x0 = std::clamp(e.x0 + (above - e.y0) * e.slope, low, high);
        if (e.y1 <= below) y1 = e.y1, x1 = e.x1;
        else x1 = std::clamp(e.x0 + (below - e.y0) * e.slope, low, high);
        if (y1 > y0) accumulate(x0, x1, (y1 - y0) * e.sign);
        if (e.y1 > below) active_[kept++] = i;
    }
    active_.resize(kept);
}

// Adds the part of an edge within one row. In each pixel, the area to the right
// of the edge is covered, and all of the pixels after it.
void Rasterizer::accumulate(float x0, float x1, float height) {
    if (x0 > x1) std::swap(x0, x1);
    int first = static_cast<int>(x0), last = static_cast<int>(x1);
    first_word_ = std::min(first_word_, first >> 6);
    last_word_ = std::max(last_word_, (last + 1) >> 6);
    if (first == last) {
        float left = (x0 + x1) / 2 - static_cast<float>(first);
        change(first, height * (1 - left));
        change(first + 1, height * left);
        return;
    }
    float per_pixel = height / (x1 - x0);
    for (int x = first; x <= last; x++) {
        float border = static_cast<float>(x), from = std::max(x0, border), to = std::min(x1, border + 1);
        float part = per_pixel * (to - from), left = (from + to) / 2 - border;
        change(x, part * (1 - left));
        change(x + 1, part * left);
    }
}

} // namespace gesso::cpu

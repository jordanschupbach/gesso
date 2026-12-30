// Finds how much of each pixel a polygon covers.
//
// For every row, each edge adds the change it makes to the coverage, compared
// with the pixel to the left; the sum from the left is then the exact area,
// not an estimate from samples. Pixels between two edges have no changes and
// come out as one run, so that large shapes are cheap.
#pragma once
#include "flatten.h"
#include "gesso.h"
#include <bit>
#include <cstdint>
#include <vector>

namespace gesso::cpu {

class Rasterizer {
public:
    // Starts a polygon on a canvas of this size.
    void begin(int width, int height);
    // Adds an edge, which may be outside the canvas; its ends must be finite.
    void line(Vec2 a, Vec2 b);
    void lines(const Polylines &polygon, Vec2 origin = {}); // all of its edges, seen from there

    // Calls run(x, y, length, alpha) for all pixels that are covered, with an
    // alpha from 1 to 255, and removes the polygon.
    template <class Run> void finish(FillRule rule, Run &&run) {
        for (int y = top_; y < bottom_; y++) {
            accumulate_row(y);
            float cover = 0;
            int x = 0; // everything before this is done
            for (int w = first_word_; w <= last_word_; w++) {
                std::uint64_t bits = touched_[static_cast<std::size_t>(w)];
                touched_[static_cast<std::size_t>(w)] = 0;
                for (; bits; bits &= bits - 1) {
                    int i = w * 64 + std::countr_zero(bits);
                    float change = change_[static_cast<std::size_t>(i)];
                    change_[static_cast<std::size_t>(i)] = 0;
                    if (i >= width_) continue;
                    if (i > x)
                        if (int alpha = to_alpha(cover, rule)) run(x, y, i - x, alpha);
                    cover += change;
                    if (int alpha = to_alpha(cover, rule)) run(i, y, 1, alpha);
                    x = i + 1;
                }
            }
            if (x < width_)
                if (int alpha = to_alpha(cover, rule)) run(x, y, width_ - x, alpha);
        }
        edges_.clear();
    }

private:
    struct Edge {
        float x0, y0, x1, y1; // y0 < y1
        float slope;          // change of x for each row
        float sign;           // 1 if the edge goes down, or -1
        int next;             // another edge that starts in the same row, or -1
    };

    static int to_alpha(float cover, FillRule rule) {
        if (cover < 0) cover = -cover;
        if (rule == FillRule::evenodd) {
            cover -= 2 * static_cast<float>(static_cast<int>(cover / 2));
            if (cover > 1) cover = 2 - cover;
        }
        return cover >= 1 ? 255 : static_cast<int>(cover * 255 + 0.5f);
    }

    void clip_x(double x0, double y0, double x1, double y1, float sign);
    void add_edge(double x0, double y0, double x1, double y1, float sign);
    void accumulate_row(int y);
    void accumulate(float x0, float x1, float height);
    void change(int x, float by) {
        change_[static_cast<std::size_t>(x)] += by;
        touched_[static_cast<std::size_t>(x >> 6)] |= std::uint64_t{1} << (x & 63);
    }

    int width_ = 0, height_ = 0;
    int top_ = 0, bottom_ = 0;            // rows with edges
    int first_word_ = 0, last_word_ = -1; // of touched_, in the current row
    std::vector<Edge> edges_;
    std::vector<int> starting_;           // for each row, the first edge that starts there, or -1
    std::vector<int> active_;             // edges in the current row
    std::vector<float> change_;           // of the coverage, for each pixel of the current row
    std::vector<std::uint64_t> touched_;  // a bit for each entry of change_ that is in use
};

} // namespace gesso::cpu

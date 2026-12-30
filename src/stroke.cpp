#include "flatten.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace gesso {
namespace {

constexpr float pi = std::numbers::pi_v<float>;

// Walks along a contour and back, each time adding the side to the left of the
// walk (with y down). The two sides and the caps make up the outline.
class Stroker {
public:
    Stroker(const Stroke &stroke, float tolerance, Polylines &out)
        : stroke_(stroke), out_(out), half_(stroke.width / 2), tolerance_(tolerance) {
        round_step_ = 2 * std::acos(1 - std::min(tolerance / half_, 1.0f));
    }

    void contour(const Polylines &lines, Polylines::Contour c) {
        points_.clear();
        for (std::size_t i = c.begin; i < c.end; i++)
            if (points_.empty() || apart(points_.back().at, lines.points[i]))
                points_.push_back({lines.points[i], lines.smooth[i] != 0});
        while (c.closed && points_.size() > 1 && !apart(points_.back().at, points_.front().at)) points_.pop_back();
        if (points_.size() < 2) return dot(points_[0].at);
        bool closed = c.closed && points_.size() > 2;
        side(closed, true);
        std::reverse(points_.begin(), points_.end());
        side(closed, false);
        if (!closed) out_.end_contour(true);
    }

private:
    struct Point {
        Vec2 at;
        bool smooth;
    };

    // Points closer than this have no useful direction between them.
    bool apart(Vec2 a, Vec2 b) const {
        Vec2 d = b - a;
        return gesso::dot(d, d) > tolerance_ * tolerance_ * 1e-2f;
    }

    static float length(Vec2 v) { return std::sqrt(gesso::dot(v, v)); }
    Vec2 offset(Vec2 direction) const { return Vec2{direction.y, -direction.x} * half_; }

    // Points between p + from and that turned by the angle, without the two ends.
    void arc(Vec2 p, Vec2 from, float angle) {
        int n = static_cast<int>(std::ceil(angle / round_step_));
        for (int i = 1; i < n; i++) {
            float t = angle * static_cast<float>(i) / static_cast<float>(n), c = std::cos(t), s = std::sin(t);
            out_.add(p + Vec2{from.x * c - from.y * s, from.x * s + from.y * c});
        }
    }

    // A contour without length: only its caps can be seen.
    void dot(Vec2 p) {
        if (stroke_.cap == Cap::butt) return;
        cap(p, {1, 0});
        cap(p, {-1, 0});
        out_.end_contour(true);
    }

    void cap(Vec2 p, Vec2 d) {
        Vec2 n = offset(d), forward = stroke_.cap == Cap::square ? d * half_ : Vec2{};
        out_.add(p + n + forward);
        if (stroke_.cap == Cap::round) arc(p, n, pi);
        out_.add(p - n + forward);
    }

    // Room is how much of the lines on both sides the inner side may take away.
    void join(Point p, Vec2 d0, Vec2 d1, float room, bool first_side) {
        float turn = cross(d0, d1), along = gesso::dot(d0, d1);
        Vec2 n0 = offset(d0), n1 = offset(d1), corner = p.at + (n0 + n1) * (1 / (1 + along));
        if (turn == 0 && along > 0) return out_.add(p.at + n0);
        // A path that turns right back has its join on one side only.
        if (turn < 0 || (turn == 0 && !first_side)) {
            // Where the two inner edges meet. If the lines are too short for that,
            // the way through the middle is always right, but its edges overlap, and
            // pixels on the border of an overlap come out a little too strong.
            if (-turn * half_ <= room * (1 + along) && turn < 0) return out_.add(corner);
            out_.add(p.at + n0);
            out_.add(p.at);
            return out_.add(p.at + n1);
        }
        out_.add(p.at + n0);
        if (p.smooth || stroke_.join == Join::round) arc(p.at, n0, std::fabs(std::atan2(turn, along)));
        else if (stroke_.join == Join::miter && 2 <= stroke_.miter_limit * stroke_.miter_limit * (1 + along))
            out_.add(corner);
        out_.add(p.at + n1);
    }

    void side(bool closed, bool first_side) {
        std::size_t n = points_.size();
        Vec2 last = closed ? points_[0].at - points_[n - 1].at : Vec2{};
        for (std::size_t i = 0; i + 1 < n || (closed && i < n); i++) {
            Vec2 next = points_[(i + 1) % n].at - points_[i].at;
            if (i || closed) {
                float a = length(last), b = length(next);
                join(points_[i], last * (1 / a), next * (1 / b), std::min(a, b) / 2, first_side);
            }
            last = next;
        }
        if (closed) out_.end_contour(true);
        else cap(points_[n - 1].at, last * (1 / length(last)));
    }

    Stroke stroke_;
    Polylines &out_;
    float half_, tolerance_, round_step_;
    std::vector<Point> points_;
};

} // namespace

void outline_stroke(const Polylines &lines, const Stroke &stroke, float tolerance, Polylines &out) {
    if (!(stroke.width > 0)) return;
    Stroker stroker(stroke, tolerance, out);
    for (const Polylines::Contour &c : lines.contours) stroker.contour(lines, c);
}

namespace {

class Dasher {
public:
    Dasher(const std::vector<float> &pattern, double start, bool dots, float tolerance, Polylines &out)
        : pattern_(pattern), dots_(dots), short_(tolerance / 8), out_(out) {
        while (start >= static_cast<double>(pattern_[first_])) {
            start -= static_cast<double>(pattern_[first_]);
            first_ = (first_ + 1) % pattern_.size();
        }
        first_left_ = static_cast<double>(pattern_[first_]) - start;
    }

    void contour(const Polylines &lines, const Polylines::Contour &c) {
        const std::size_t n = c.end - c.begin;
        std::size_t index = first_;
        double left = first_left_; // of this dash or gap
        bool on = index % 2 == 0, broken = false;
        const bool starts_on = on;
        dash_.clear(), begin_.clear();
        if (on) dash_.push_back({lines.points[c.begin], false});
        for (std::size_t i = 1; i < n + c.closed; i++) {
            const Vec2 a = lines.points[c.begin + i - 1], b = lines.points[c.begin + i % n], way = b - a;
            const double length = std::sqrt(static_cast<double>(way.x) * static_cast<double>(way.x) + static_cast<double>(way.y) * static_cast<double>(way.y));
            if (!(length > 0)) continue;
            const Vec2 direction = way * static_cast<float>(1 / length);
            double at = 0;
            while (left <= length - at) {
                at += left;
                const Vec2 p = a + way * static_cast<float>(at / length);
                if (on) {
                    dash_.push_back({p, false});
                    // That at the start of a closed contour may go on where the contour ends.
                    if (c.closed && starts_on && !broken) begin_ = dash_;
                    else end_dash();
                    broken = true;
                }
                index = (index + 1) % pattern_.size();
                left = static_cast<double>(pattern_[index]);
                on = !on;
                dash_.clear();
                if (on && left > 0) dash_.push_back({p, false});
                else if (on) { // a dot, just long enough to have a direction
                    if (dots_) dash_ = {{p - direction * short_, false}, {p + direction * short_, false}}, end_dash();
                    index = (index + 1) % pattern_.size();
                    left = static_cast<double>(pattern_[index]);
                    on = false;
                    dash_.clear();
                }
                broken = true;
            }
            left -= length - at;
            if (!on) continue;
            // A dash that has only just begun is not one yet: it may be the end of the line.
            const Vec2 so_far = b - dash_[0].at;
            if (dash_.size() > 1 || dot(so_far, so_far) > short_ * short_) dash_.push_back({b, lines.smooth[c.begin + i % n] != 0});
        }
        if (!broken) { // a single dash or gap
            if (!starts_on) return;
            for (std::size_t i = c.begin; i < c.end; i++) out_.add(lines.points[i], lines.smooth[i] != 0);
            return out_.end_contour(c.closed);
        }
        if (!begin_.empty()) {
            if (on) dash_.pop_back(); // the same point
            else dash_.clear();
            dash_.insert(dash_.end(), begin_.begin(), begin_.end());
            end_dash();
        } else if (on) end_dash();
    }

private:
    struct Point {
        Vec2 at;
        bool smooth;
    };
    void end_dash() {
        if (dash_.size() < 2) return;
        for (const Point &p : dash_) out_.add(p.at, p.smooth);
        out_.end_contour(false);
    }

    const std::vector<float> &pattern_;
    std::size_t first_ = 0;
    double first_left_ = 0;
    bool dots_;
    float short_;
    Polylines &out_;
    std::vector<Point> dash_, begin_;
};

} // namespace

void cut_into_dashes(const Polylines &lines, const Stroke &stroke, float tolerance, Polylines &out) {
    std::vector<float> pattern = stroke.dashes;
    if (pattern.size() % 2) pattern.insert(pattern.end(), stroke.dashes.begin(), stroke.dashes.end());
    double sum = 0, all = 0;
    bool possible = std::isfinite(stroke.dash_offset);
    for (float length : pattern) possible &= length >= 0 && std::isfinite(length), sum += static_cast<double>(length);
    for (const Polylines::Contour &c : lines.contours)
        for (std::size_t i = c.begin; i < c.end; i++) {
            const Vec2 d = lines.points[i] - lines.points[i > c.begin ? i - 1 : c.end - 1];
            all += static_cast<double>(std::sqrt(dot(d, d)));
        }
    // Nobody can see a million dashes.
    if (!possible || !(sum > 0) || !(all / sum * static_cast<double>(pattern.size()) < 1e6)) {
        out = lines;
        return;
    }
    double start = std::fmod(static_cast<double>(stroke.dash_offset), sum);
    if (start < 0) start += sum;
    if (start >= sum) start = 0;
    Dasher dasher(pattern, start, stroke.cap != Cap::butt, tolerance, out);
    for (const Polylines::Contour &c : lines.contours) dasher.contour(lines, c);
}

} // namespace gesso

#include "gesso.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace gesso {

static constexpr float pi = std::numbers::pi_v<float>;

// After close(), drawing goes on from the start of the closed contour, which
// flatten() knows; only a path without any contour needs one.
void Path::start_if_needed(Vec2 p) {
    if (verbs_.empty()) move_to(p);
}

Path &Path::move_to(Vec2 p) {
    verbs_.push_back(Verb::move);
    points_.push_back(p);
    return *this;
}

Path &Path::line_to(Vec2 p) {
    start_if_needed(p);
    verbs_.push_back(Verb::line);
    points_.push_back(p);
    return *this;
}

Path &Path::quad_to(Vec2 control, Vec2 p) {
    start_if_needed(control);
    verbs_.push_back(Verb::quad);
    points_.insert(points_.end(), {control, p});
    return *this;
}

Path &Path::cubic_to(Vec2 control1, Vec2 control2, Vec2 p) {
    start_if_needed(control1);
    verbs_.push_back(Verb::cubic);
    points_.insert(points_.end(), {control1, control2, p});
    return *this;
}

Path &Path::close() {
    if (!verbs_.empty() && verbs_.back() != Verb::close) verbs_.push_back(Verb::close);
    return *this;
}

Path &Path::arc(Vec2 center, float radius, float from, float to) {
    // One cubic for each quarter at most, which is off by less than 0.03% of the radius.
    int n = std::clamp(static_cast<int>(std::ceil(std::fabs(to - from) / (pi / 2) - 1e-3f)), 1, 1000);
    float step = (to - from) / static_cast<float>(n), k = 4.0f / 3 * std::tan(step / 4);
    Vec2 d = {std::cos(from), std::sin(from)};
    if (verbs_.empty() || verbs_.back() == Verb::close) move_to(center + d * radius);
    else line_to(center + d * radius);
    for (int i = 1; i <= n; i++) {
        float angle = from + step * static_cast<float>(i);
        Vec2 e = {std::cos(angle), std::sin(angle)};
        cubic_to(center + (d + Vec2{-d.y, d.x} * k) * radius, center + (e - Vec2{-e.y, e.x} * k) * radius,
                 center + e * radius);
        d = e;
    }
    return *this;
}

Path &Path::rect(Vec2 corner, Vec2 size) {
    return move_to(corner)
        .line_to({corner.x + size.x, corner.y})
        .line_to(corner + size)
        .line_to({corner.x, corner.y + size.y})
        .close();
}

Path &Path::rounded_rect(Vec2 corner, Vec2 size, float radius) {
    float r = std::min(radius, std::min(std::fabs(size.x), std::fabs(size.y)) / 2);
    if (!(r > 0)) return rect(corner, size);
    Vec2 a = {std::min(corner.x, corner.x + size.x), std::min(corner.y, corner.y + size.y)};
    Vec2 b = {std::max(corner.x, corner.x + size.x), std::max(corner.y, corner.y + size.y)};
    move_to({a.x + r, a.y});
    arc({b.x - r, a.y + r}, r, -pi / 2, 0);
    arc({b.x - r, b.y - r}, r, 0, pi / 2);
    arc({a.x + r, b.y - r}, r, pi / 2, pi);
    arc({a.x + r, a.y + r}, r, pi, pi * 3 / 2);
    return close();
}

Path &Path::circle(Vec2 center, float radius) {
    return move_to(center + Vec2{radius, 0}).arc(center, radius, 0, 2 * pi).close();
}

} // namespace gesso

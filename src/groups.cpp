#include "groups.h"
#include <algorithm>
#include <cmath>

namespace gesso {

unsigned group_alpha(const Scene::Draw &draw) {
    return draw.opacity > 0 ? static_cast<unsigned>(std::min(draw.opacity, 1.0f) * 255 + 0.5f) : 0;
}

bool is_plain_group(const Scene::Draw &draw) {
    return draw.kind == Scene::Draw::Kind::group && !draw.clip && group_alpha(draw) == 255 && !has_effects(draw);
}

std::size_t end_of_group(const Scene &scene, std::size_t begin) {
    std::size_t depth = 1;
    for (std::size_t i = begin + 1; i < scene.draws.size(); i++) {
        if (begins_group(scene.draws[i])) depth++;
        else if (scene.draws[i].kind == Scene::Draw::Kind::end_group && --depth == 0) return i;
    }
    return scene.draws.size() - 1;
}

std::vector<char> find_read_groups(const Scene &scene) {
    using Kind = Scene::Draw::Kind;
    if (std::none_of(scene.draws.begin(), scene.draws.end(), [](const Scene::Draw &d) { return d.kind == Kind::blur_behind; })) return {};
    const std::size_t count = scene.draws.size();
    std::vector<char> read(count + 1);
    std::vector<std::size_t> open = {count}; // plain groups are part of the one around them
    for (std::size_t i = 0; i < count; i++) {
        const Scene::Draw &draw = scene.draws[i];
        if (begins_group(draw)) open.push_back(is_plain_group(draw) ? open.back() : i);
        else if (draw.kind == Kind::end_group && open.size() > 1) open.pop_back();
        else if (draw.kind == Kind::blur_behind) read[open.back()] = 1;
    }
    return read;
}

Area outline_group(const Scene::Draw &draw, const Area &within, Polylines &lines, Polylines &polygon) {
    if (draw.kind != Scene::Draw::Kind::group) {
        if (!outline(draw, lines, polygon)) return {};
    } else { // more than the area, so that no edge of it is seen
        auto left = static_cast<float>(within.left - 32), top = static_cast<float>(within.top - 32);
        Path all;
        all.rect({left, top}, {static_cast<float>(within.right + 32) - left, static_cast<float>(within.bottom + 32) - top});
        if (!outline({.path = std::move(all), .paint = {}, .transform = {}, .stroke = {}, .clip = draw.clip}, lines, polygon)) return {};
    }
    Vec2 low = polygon.points[0], high = low;
    for (Vec2 p : polygon.points) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y)};
    }
    auto limit = [](float v, int from, int to) { return static_cast<int>(std::clamp(v, static_cast<float>(from), static_cast<float>(to))); };
    return {limit(std::floor(low.x), within.left, within.right), limit(std::floor(low.y), within.top, within.bottom),
            limit(std::ceil(high.x), within.left, within.right), limit(std::ceil(high.y), within.top, within.bottom)};
}

// Less than a fifth of a pixel makes no difference.
static float clean_blur(float blur) { return blur >= 0.2f ? std::min(blur, 300.0f) : 0; }

float group_blur(const Scene::Draw &draw) { return clean_blur(draw.blur); }

const Shadow *group_shadow(const Scene::Draw &draw) {
    if (!draw.shadow || !(draw.shadow->color.a > 0)) return nullptr;
    const Vec2 offset = draw.shadow->offset;
    return std::fabs(offset.x) < 1e5f && std::fabs(offset.y) < 1e5f ? &*draw.shadow : nullptr;
}

float shadow_blur(const Scene::Draw &draw) {
    const float a = group_blur(draw), b = clean_blur(draw.shadow->blur);
    return clean_blur(std::sqrt(a * a + b * b));
}

Area area_with_effects(const Scene::Draw &draw, const Area &shown, const Area &canvas) {
    auto reach = [](float blur) { return blur > 0 ? static_cast<int>(std::ceil(3 * blur)) + 4 * Blur(blur).factor + 2 : 1; };
    Area all = shown.grown(reach(group_blur(draw)));
    if (const Shadow *shadow = group_shadow(draw)) {
        const Area far = shown.grown(reach(shadow_blur(draw)) + 1);
        const int x = static_cast<int>(std::floor(shadow->offset.x)), y = static_cast<int>(std::floor(shadow->offset.y));
        all = {std::min(all.left, far.left - x), std::min(all.top, far.top - y), std::max(all.right, far.right - x),
               std::max(all.bottom, far.bottom - y)};
    }
    all = intersect(all, canvas.grown(2048)); // however far away the shadow is
    // Tiles are never cut off by this.
    return {divide_down(all.left, 16) * 16, divide_down(all.top, 16) * 16, divide_up(all.right, 16) * 16, divide_up(all.bottom, 16) * 16};
}

Blur::Blur(float of) : factor(std::max(1, static_cast<int>(of / 3))), radius(0), sigma(0) {
    if (!(of > 0)) return;
    // The squares and what is done between pixels in the end blur a little as well.
    const float f = static_cast<float>(factor);
    float square = of * of / (f * f);
    if (factor > 1) square -= (1 - 1 / (f * f)) / 12 + 1 / 6.0f;
    sigma = std::sqrt(square);
    radius = static_cast<int>(std::ceil(3 * sigma));
}

// Where pixels are in smaller ones.
static double smaller(const Blur &blur, double place, float offset) {
    return (place - static_cast<double>(offset) + 0.5) / blur.factor - 0.5;
}
static double larger(const Blur &blur, double place, float offset) {
    return (place + 0.5) * blur.factor - 0.5 + static_cast<double>(offset);
}

BlurSteps blur_steps(const Blur &blur, const Area &drawn, const Area &shown, Vec2 offset) {
    const int f = blur.factor, r = blur.radius;
    const Area small = {divide_down(drawn.left, f), divide_down(drawn.top, f), divide_up(drawn.right, f), divide_up(drawn.bottom, f)};
    auto down = [&](int place, float by) { return static_cast<int>(std::floor(smaller(blur, place, by))); };
    const Area needed = {down(shown.left, offset.x), down(shown.top, offset.y), down(shown.right - 1, offset.x) + 3,
                         down(shown.bottom - 1, offset.y) + 3};
    const Area result = intersect(small.grown(r + 1), needed);
    return {small, {result.left, std::max(small.top, result.top - r), result.right, std::min(small.bottom, result.bottom + r)}, result};
}

BlurSteps blur_steps_behind(const Blur &blur, const Area &shown, const Area &all) {
    // No square is cut off by this, except at the border of all.
    const int f = blur.factor, more = blur.radius + 3;
    const Area near = {(divide_down(shown.left, f) - more) * f, (divide_down(shown.top, f) - more) * f,
                       (divide_up(shown.right, f) + more) * f, (divide_up(shown.bottom, f) + more) * f};
    BlurSteps steps = blur_steps(blur, intersect(near, all), shown, {});
    steps.only_inside = true;
    return steps;
}

Vec2 place_of_result(const Blur &blur, const Area &result, Vec2 offset) {
    return {static_cast<float>(smaller(blur, 0, offset.x) - result.left), static_cast<float>(smaller(blur, 0, offset.y) - result.top)};
}

Area reach_of_result(const Blur &blur, const Area &result, Vec2 offset) {
    // Places are rounded to 1 / 256.
    auto first = [&](int side, float by) { return static_cast<int>(std::ceil(larger(blur, side, by))); };
    auto after = [&](int side, float by) { return static_cast<int>(std::ceil(larger(blur, side - 1 - 1 / 128.0, by))); };
    return {first(result.left, offset.x), first(result.top, offset.y), after(result.right, offset.x), after(result.bottom, offset.y)};
}

} // namespace gesso

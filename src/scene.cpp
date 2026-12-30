#include "gesso.h"
#include <cmath>
#include <utility>

namespace gesso {

Affine Affine::rotate(float angle) {
    float c = std::cos(angle), s = std::sin(angle);
    return {c, s, -s, c, 0, 0};
}

Affine Affine::inverse() const {
    float k = 1 / determinant();
    return {d * k, -b * k, -c * k, a * k, (c * f - d * e) * k, (b * e - a * f) * k};
}

Affine operator*(const Affine &m, const Affine &n) {
    return {m.a * n.a + m.c * n.b,       m.b * n.a + m.d * n.b,       m.a * n.c + m.c * n.d,
            m.b * n.c + m.d * n.d,       m.a * n.e + m.c * n.f + m.e, m.b * n.e + m.d * n.f + m.f};
}

void Scene::fill(Path path, Paint paint, const Affine &transform, FillRule rule) {
    draws.push_back({std::move(path), std::move(paint), transform, rule, std::nullopt, clip});
}

void Scene::stroke(Path path, const Stroke &stroke, Paint paint, const Affine &transform) {
    draws.push_back({std::move(path), std::move(paint), transform, FillRule::nonzero, stroke, clip});
}

void Scene::text(const Font &font, std::string_view text, Vec2 start, float size, Paint paint, const Affine &transform, Direction direction) {
    const std::size_t place = draws.size();
    draws.push_back({{}, std::move(paint), transform, FillRule::nonzero, std::nullopt, clip, Text{font, size, font.glyphs(text, start, size, direction)}});
    std::vector<Glyph> glyphs = std::move(draws[place].text->glyphs);
    font.draw_in_color(glyphs, size, Paint(draws[place].paint), transform, *this);
    if (glyphs.empty() && draws.size() > place + 1) draws.erase(draws.begin() + static_cast<std::ptrdiff_t>(place)); // only pictures
    else draws[place].text->glyphs = std::move(glyphs);
}

void Scene::picture(const Picture &picture, Vec2 corner, Vec2 size, float alpha, const Affine &transform) {
    fill(Path().rect(corner, size), PicturePaint{picture, corner, size, alpha}, transform);
}

void Scene::begin_group(float opacity) {
    draws.push_back({.path = {}, .paint = {}, .transform = {}, .stroke = {}, .clip = clip, .kind = Draw::Kind::group, .opacity = opacity});
}

void Scene::begin_group(Path inside, float opacity, const Affine &transform, FillRule rule) {
    draws.push_back({.path = std::move(inside), .paint = {}, .transform = transform, .rule = rule, .stroke = {}, .clip = clip,
                     .kind = Draw::Kind::clipped_group, .opacity = opacity});
}

void Scene::begin_blur(float blur) {
    begin_group();
    draws.back().blur = blur;
}

void Scene::begin_shadow(const Shadow &shadow) {
    begin_group();
    draws.back().shadow = shadow;
}

void Scene::blur_behind(Path inside, float blur, const Affine &transform, FillRule rule) {
    draws.push_back({.path = std::move(inside), .paint = {}, .transform = transform, .rule = rule, .stroke = {}, .clip = clip,
                     .kind = Draw::Kind::blur_behind, .blur = blur});
}

void Scene::end_group() {
    draws.push_back({.path = {}, .paint = {}, .transform = {}, .stroke = {}, .kind = Draw::Kind::end_group});
}

} // namespace gesso

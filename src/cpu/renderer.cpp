// The CPU backend.
#include "flatten.h"
#include "gesso_window.h"
#include "glyphs.h"
#include "gradient.h"
#include "groups.h"
#include "pixels.h"
#include "cpu/blur.h"
#include "cpu/raster.h"
#include "cpu/sampler.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace gesso {
namespace cpu {
namespace {

class CpuRenderer : public Renderer {
public:
    std::string name() const override { return "CPU"; }

    void render(const Scene &scene, Image &onto) override {
        glyphs_.begin_frame();
        if (std::exchange(drawing_, true)) layers_.clear(); // the last frame failed, so they are not empty
        open_.clear();
        depth_ = 0;
        image_ = {0, 0, onto.width, onto.height};
        canvas_ = {onto.pixels.data(), onto.width, image_, nullptr, {}};
        for (std::size_t i = 0; i < scene.draws.size(); i++) {
            const Scene::Draw &draw = scene.draws[i];
            if (begins_group(draw)) {
                if (!begin_group(draw)) i = end_of_group(scene, i);
            } else if (draw.kind == Scene::Draw::Kind::end_group) {
                if (!open_.empty()) end_group();
            } else if (draw.kind == Scene::Draw::Kind::blur_behind) {
                blur_behind(draw);
            } else if (glyphs_.can_draw(draw)) {
                paint(draw, [&](auto run) { text(draw, run); });
            } else if (outline(draw, lines_, polygon_)) {
                paint(draw, [&](auto run) { polygon(draw.rule, canvas_.area, run); });
            }
        }
        while (!open_.empty()) end_group();
        drawing_ = false;
    }

    void show(const Scene &scene, Color background, Window &window) override {
        window.frame().clear(background);
        render(scene, window.frame());
        window.present();
    }

private:
    // Which pixels of a row were drawn.
    struct Used {
        int first = 1 << 30, last = 0; // last is the one after them
    };
    // What is drawn into: the image, or the part of it that a group can cover.
    struct Canvas {
        std::uint32_t *pixels;
        std::ptrdiff_t stride; // from one row to the next
        Area area;
        Used *used;   // for each row; null for the image
        Area drawn;   // where something was drawn, if it is a group
    };
    // The picture of a group. While it is not in use, all of its pixels are 0, so that a
    // small group costs little, however large it could have been.
    struct Layer {
        std::vector<std::uint32_t> pixels;
        std::vector<Used> used;
        Polylines shape; // in which it is shown
        Area shown;      // what that covers
        const Scene::Draw *draw;
    };

    // The place of n pixels in a row, to draw there.
    std::uint32_t *pixels(int x, int y, int n) {
        std::ptrdiff_t row = y - canvas_.area.top;
        if (canvas_.used) {
            Used &used = canvas_.used[row];
            used.first = std::min(used.first, x), used.last = std::max(used.last, x + n);
            Area &d = canvas_.drawn;
            d.left = std::min(d.left, x), d.right = std::max(d.right, x + n);
            d.top = std::min(d.top, y), d.bottom = std::max(d.bottom, y + 1);
        }
        return canvas_.pixels + row * canvas_.stride + (x - canvas_.area.left);
    }

    // Returns false if nothing of the group can be seen.
    bool begin_group(const Scene::Draw &draw) {
        if (!group_alpha(draw)) return false;
        if (is_plain_group(draw)) return open_.push_back({}), true;
        const Area shown = outline_group(draw, canvas_.area, lines_, polygon_);
        if (shown.empty()) return false;
        const Area area = has_effects(draw) ? area_with_effects(draw, shown, image_) : shown;
        if (depth_ == layers_.size()) layers_.emplace_back();
        Layer &layer = layers_[depth_++];
        auto width = static_cast<std::size_t>(area.right - area.left), height = static_cast<std::size_t>(area.bottom - area.top);
        if (layer.pixels.size() < width * height) layer.pixels.resize(width * height);
        if (layer.used.size() < height) layer.used.resize(height);
        std::swap(layer.shape, polygon_);
        layer.shown = shown;
        layer.draw = &draw;
        open_.push_back(canvas_);
        canvas_ = {layer.pixels.data(), static_cast<std::ptrdiff_t>(width), area, layer.used.data(), {area.right, area.bottom, area.left, area.top}};
        return true;
    }

    void end_group() {
        const Canvas outside = open_.back(), inside = canvas_;
        open_.pop_back();
        if (!outside.pixels) return; // a plain group
        canvas_ = outside;
        Layer &layer = layers_[--depth_];
        const Area &drawn = inside.drawn;
        if (drawn.empty()) return;
        std::swap(layer.shape, polygon_);
        const Scene::Draw &draw = *layer.draw;
        if (const Shadow *shadow = group_shadow(draw)) {
            const std::uint32_t color = to_pixel(shadow->color);
            blurred(layer, inside, shadow_blur(draw), shadow->offset, &color);
        }
        if (group_blur(draw) > 0) blurred(layer, inside, group_blur(draw), {}, nullptr);
        else polygon(draw.rule, intersect(drawn, layer.shown), [&](int x, int y, int n, int alpha) {
            const Used used = inside.used[y - inside.area.top];
            const int first = std::max(x, used.first), last = std::min(x + n, used.last);
            if (first >= last) return;
            const std::uint32_t *from = inside.pixels + (y - inside.area.top) * inside.stride + (first - inside.area.left);
            blend(pixels(first, y, last - first), from, last - first, scale(group_alpha(draw), static_cast<unsigned>(alpha)));
        });
        for (int y = drawn.top - inside.area.top; y < drawn.bottom - inside.area.top; y++) {
            const Used used = std::exchange(inside.used[y], {});
            std::uint32_t *row = inside.pixels + y * inside.stride - inside.area.left;
            if (used.first < used.last) std::fill(row + used.first, row + used.last, 0u);
        }
    }

    // Draws what is in the layer, blurred and moved, in its own colors or in a single one.
    void blurred(const Layer &layer, const Canvas &from, float amount, Vec2 offset, const std::uint32_t *color) {
        const Blur blur(amount);
        const BlurSteps steps = blur_steps(blur, from.drawn, layer.shown, offset);
        if (steps.empty()) return;
        const Image &result = blurrer_.run(from.pixels, from.area, from.drawn, blur, steps, color != nullptr);
        const float size = 1 / static_cast<float>(blur.factor);
        const Vec2 start = place_of_result(blur, steps.result, offset);
        const Sampler sampler(result, {size, 0, 0, size, start.x, start.y});
        const unsigned opacity = group_alpha(*layer.draw);
        polygon(layer.draw->rule, intersect(reach_of_result(blur, steps.result, offset), layer.shown), [&](int x, int y, int n, int alpha) {
            if (row_.size() < static_cast<std::size_t>(n)) row_.resize(static_cast<std::size_t>(n));
            sampler.read(x, y, n, row_.data());
            if (color)
                for (int i = 0; i < n; i++) row_[static_cast<std::size_t>(i)] = scale(*color, row_[static_cast<std::size_t>(i)] >> 24);
            blend(pixels(x, y, n), row_.data(), n, scale(opacity, static_cast<unsigned>(alpha)));
        });
    }

    void blur_behind(const Scene::Draw &draw) {
        const float amount = group_blur(draw);
        if (!(amount > 0) || (canvas_.used && canvas_.drawn.empty())) return;
        const Area all = canvas_.area, shown = outline_group(draw, all, lines_, polygon_);
        if (shown.empty()) return;
        const Blur blur(amount);
        const BlurSteps steps = blur_steps_behind(blur, shown, all);
        if (steps.empty()) return;
        const Image &result = blurrer_.run(canvas_.pixels, all, all, blur, steps, false);
        const float size = 1 / static_cast<float>(blur.factor);
        const Vec2 start = place_of_result(blur, steps.result, {});
        const Sampler sampler(result, {size, 0, 0, size, start.x, start.y});
        polygon(draw.rule, intersect(reach_of_result(blur, steps.result, {}), shown), [&](int x, int y, int n, int alpha) {
            if (row_.size() < static_cast<std::size_t>(n)) row_.resize(static_cast<std::size_t>(n));
            sampler.read(x, y, n, row_.data());
            replace(pixels(x, y, n), row_.data(), n, static_cast<unsigned>(alpha));
        });
    }

    // Calls run(x, y, length, alpha) for what the polygon covers of the area.
    template <class Run> void polygon(FillRule rule, const Area &a, Run run) {
        if (a.empty()) return;
        raster_.begin(a.right - a.left, a.bottom - a.top);
        raster_.lines(polygon_, {static_cast<float>(a.left), static_cast<float>(a.top)});
        raster_.finish(rule, [&](int x, int y, int n, int alpha) { run(x + a.left, y + a.top, n, alpha); });
    }

    template <class Run> void text(const Scene::Draw &draw, Run run) {
        glyphs_.draw(draw, canvas_.area, [&](const Glyphs::Mask &mask, int left, int top, bool) {
            const Area &a = canvas_.area;
            int first = std::max(left, a.left), last = std::min(left + mask.width, a.right);
            for (int y = std::max(top, a.top); y < std::min(top + mask.height, a.bottom); y++) {
                const std::uint8_t *alpha = mask.alpha.data() + static_cast<std::ptrdiff_t>(y - top) * mask.width - left;
                for (int x = first; x < last; x++)
                    if (alpha[x]) run(x, y, 1, alpha[x]);
            }
        }, [&](const Scene::Draw &one) {
            if (outline(one, lines_, polygon_)) polygon(one.rule, canvas_.area, run);
        });
    }

    // Calls shape(run), where run colors pixels.
    template <class Shape> void paint(const Scene::Draw &draw, Shape shape) {
        Shading s = shade(draw);
        const Affine m = s.map;
        if (s.kind == Shading::Kind::solid)
            shape([&](int x, int y, int n, int alpha) {
                blend(pixels(x, y, n), n, alpha == 255 ? s.color : scale(s.color, static_cast<unsigned>(alpha)));
            });
        else if (s.kind == Shading::Kind::picture) picture(shape, s);
        else if (s.kind == Shading::Kind::linear)
            gradient(shape, *s.stops, [=](float x, float y) { return m.e + x * m.a + y * m.c; });
        else
            gradient(shape, *s.stops, [=](float x, float y) {
                Vec2 p = m * Vec2{x, y};
                return std::sqrt(dot(p, p));
            });
    }

    template <class Shape, class Position>
    void gradient(Shape shape, const std::vector<Stop> &stops, Position position) {
        Ramp ramp(stops);
        shape([&](int x, int y, int n, int alpha) {
            std::uint32_t *to = pixels(x, y, n);
            float row = static_cast<float>(y);
            if (alpha == 255 && ramp.opaque()) {
                for (int i = 0; i < n; i++) to[i] = ramp(position(static_cast<float>(x + i), row));
                return;
            }
            for (int i = 0; i < n; i++) {
                std::uint32_t source = scale(ramp(position(static_cast<float>(x + i), row)), static_cast<unsigned>(alpha));
                to[i] = source + scale(to[i], 255 - (source >> 24));
            }
        });
    }

    template <class Shape> void picture(Shape shape, const Shading &s) {
        Sampler sampler(*s.image, s.map);
        shape([&](int x, int y, int n, int alpha) {
            std::uint32_t *to = pixels(x, y, n);
            unsigned a = s.alpha == 255 ? static_cast<unsigned>(alpha) : scale(s.alpha, static_cast<unsigned>(alpha));
            if (a == 255 && s.opaque) return sampler.read(x, y, n, to);
            if (row_.size() < static_cast<std::size_t>(n)) row_.resize(static_cast<std::size_t>(n));
            sampler.read(x, y, n, row_.data());
            blend(to, row_.data(), n, a);
        });
    }

    Area image_ = {};
    Canvas canvas_ = {};
    std::vector<Layer> layers_;  // for groups in groups in groups
    std::size_t depth_ = 0;      // how many of them are in use
    std::vector<Canvas> open_;   // for each group that has not ended, what is around it; empty for plain ones
    bool drawing_ = false;
    Blurrer blurrer_;
    Rasterizer raster_;
    std::vector<std::uint32_t> row_; // of a picture
    Polylines lines_, polygon_;
    Glyphs glyphs_;
};

} // namespace
} // namespace cpu

std::unique_ptr<Renderer> cpu_renderer() { return std::make_unique<cpu::CpuRenderer>(); }

} // namespace gesso

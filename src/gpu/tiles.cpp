#include "gpu/tiles.h"
#include "gradient.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace gesso::gpu {

static constexpr double size = tile_size;
static constexpr Area everywhere = {-(1 << 20), -(1 << 20), 1 << 20, 1 << 20};

void Tiler::build(const Scene &scene, int width, int height, Frame &frame, bool can_read_target) {
    if (width > 32768 || height > 32768) throw std::runtime_error("the image is too large for the GPU");
    frame.tiles.clear();
    frame.edges.clear();
    frame.shapes.clear();
    frame.data.clear();
    images_.clear();
    uses_.clear();
    glyphs_.begin_frame();
    groups_.clear();
    layer_ = 0;
    canvas_ = limits_ = {0, 0, width, height};
    frame.layers = frame.layer_width = frame.layer_height = 0;
    frame.passes.assign(1, {0, 0, 0, 1, false, canvas_, 0, 0});
    frame.reads_target = false;
    const std::vector<char> read = find_read_groups(scene);
    static const Scene::Draw everything = {.path = {}, .paint = {}, .transform = {}, .stroke = {}, .kind = Scene::Draw::Kind::group};
    if (!can_read_target && !read.empty() && read.back() && !outline_group(everything, canvas_, lines_, polygon_).empty())
        open_layer(everything, canvas_, true, frame);
    const std::size_t outermost = groups_.size();
    for (std::size_t i = 0; i < scene.draws.size(); i++) {
        const Scene::Draw &draw = scene.draws[i];
        if (begins_group(draw)) {
            if (!begin_group(draw, !read.empty() && read[i], frame)) i = end_of_group(scene, i);
            continue;
        }
        if (draw.kind == Scene::Draw::Kind::end_group) {
            if (groups_.size() > outermost) end_group(frame);
            continue;
        }
        if (draw.kind == Scene::Draw::Kind::blur_behind) {
            blur_behind(draw, frame);
            continue;
        }
        std::size_t before = frame.tiles.size();
        if (glyphs_.can_draw(draw))
            glyphs_.draw(draw, limits_,
                         [&](Glyphs::Mask &m, int x, int y, bool is_new) { mask(m, x, y, is_new, frame); },
                         [&](const Scene::Draw &one) {
                             if (outline(one, lines_, polygon_)) polygon(one.rule, frame);
                         });
        else if (outline(draw, lines_, polygon_)) polygon(draw.rule, frame);
        if (frame.tiles.size() == before) continue;

        Shading s = shade(draw);
        const Affine &m = s.map;
        Shape shape = {{m.a, m.b, m.c, m.d, m.e, m.f}, s.color,
                       static_cast<std::uint32_t>(s.kind) + (draw.rule == FillRule::evenodd ? 4 : 0)};
        if (s.stops) {
            shape.color = static_cast<std::uint32_t>(frame.data.size());
            Ramp ramp(*s.stops);
            frame.data.insert(frame.data.end(), ramp.colors().begin(), ramp.colors().end());
        }
        if (s.image) uses_.push_back({s, limits_, frame.shapes.size(), before, frame.tiles.size()});
        frame.shapes.push_back(shape);
    }
    while (!groups_.empty()) end_group(frame);
    finish_pass(frame);
    for (Pass &pass : frame.passes)
        if (pass.layer == 0) pass.area = intersect(pass.area, canvas_);
    pictures(frame);
}

void Tiler::start_pass(Frame &frame, int layer, int source, bool clear, const Area &area) {
    finish_pass(frame);
    frame.passes.push_back({static_cast<std::uint32_t>(frame.tiles.size()), 0, layer, source, clear, area, 0, 0});
    frame.layers = std::max(frame.layers, layer);
}

// Says which part of the canvas is in the layer, for its passes from the first one on.
void Tiler::place_layer(Frame &frame, std::size_t first_pass, int layer, const Area &area) {
    for (std::size_t i = first_pass; i < frame.passes.size(); i++) {
        Pass &pass = frame.passes[i];
        if (pass.layer != layer) continue;
        pass.area = intersect(pass.area, area);
        pass.x = area.left, pass.y = area.top;
    }
    frame.layer_width = std::max(frame.layer_width, area.width());
    frame.layer_height = std::max(frame.layer_height, area.height());
}

// Returns false if nothing of it can be seen.
bool Tiler::begin_group(const Scene::Draw &draw, bool read, Frame &frame) {
    if (!group_alpha(draw)) return false;
    if (is_plain_group(draw)) return groups_.push_back({}), true;
    const Area shown = outline_group(draw, limits_, lines_, polygon_);
    if (shown.empty()) return false;
    open_layer(draw, shown, read, frame);
    return true;
}

// For a group in the shape of the polygon.
void Tiler::open_layer(const Scene::Draw &draw, const Area &shown, bool read, Frame &frame) {
    groups_.push_back({&draw, limits_, shown, std::exchange(polygon_, {}), frame.tiles.size(), frame.passes.size(), uses_.size(), read});
    limits_ = has_effects(draw) ? area_with_effects(draw, shown, canvas_) : shown;
    layer_++;
    start_pass(frame, layer_, layer_ + 1, true, everywhere);
}

// Several passes read what the layer has so far, and then one draws into it again.
void Tiler::blur_behind(const Scene::Draw &draw, Frame &frame) {
    if (!(group_blur(draw) > 0)) return;
    const auto group = std::find_if(groups_.rbegin(), groups_.rend(), [](const Group &g) { return g.draw; });
    if (group != groups_.rend() && group->first_tile == frame.tiles.size()) return; // nothing is there
    const Area all = limits_, shown = outline_group(draw, all, lines_, polygon_);
    if (shown.empty()) return;
    const Blur blur(group_blur(draw));
    const BlurSteps steps = blur_steps_behind(blur, shown, all);
    if (steps.empty()) return;
    show_steps({&draw, all, shown, {}, 0, 0, 0, false}, blur, steps, {}, nullptr, layer_, all, frame);
    frame.reads_target |= layer_ == 0;
    limits_ = all;
    start_pass(frame, layer_, layer_ + 1, false, everywhere);
}

void Tiler::end_group(Frame &frame) {
    Group group = std::move(groups_.back());
    groups_.pop_back();
    if (!group.draw) return;
    layer_--;
    // Only what is in the layer has to be shown.
    const Area drawn = intersect(area_of(frame, group.first_tile, frame.tiles.size()), limits_);
    polygon_ = std::move(group.shape);
    const bool seen = !drawn.empty() && (has_effects(*group.draw) || group.read ? show_effects(group, drawn, frame) : show_plain(group, drawn, frame));
    limits_ = group.outside;
    if (seen) return;
    frame.tiles.resize(group.first_tile);
    frame.passes.resize(group.first_pass);
    uses_.resize(group.first_use);
    start_pass(frame, layer_, layer_ + 1, false, everywhere);
}

static std::uint32_t show(const Scene::Draw &draw, std::uint32_t kind) {
    return kind | (draw.rule == FillRule::evenodd ? 4 : 0) | group_alpha(draw) << 8;
}

// In the same pass as what comes after the group. All that its tiles show is cleared before.
bool Tiler::show_plain(const Group &group, const Area &drawn, Frame &frame) {
    const std::size_t first = frame.tiles.size();
    limits_ = drawn;
    start_pass(frame, layer_, layer_ + 1, false, everywhere);
    polygon(group.draw->rule, frame);
    if (frame.tiles.size() == first) return false;
    const Area area = area_of(frame, first, frame.tiles.size());
    place_layer(frame, group.first_pass, layer_ + 1, area);
    frame.shapes.push_back({{1, 0, 0, 0, static_cast<float>(-area.left), static_cast<float>(-area.top)}, 0, show(*group.draw, show_layer)});
    return true;
}

bool Tiler::show_effects(const Group &group, const Area &drawn, Frame &frame) {
    const Scene::Draw &draw = *group.draw;
    finish_pass(frame);
    const Area area = group.read ? limits_ : drawn.grown(1); // with a border of nothing
    place_layer(frame, group.first_pass, layer_ + 1, area);
    bool seen = false;
    if (const Shadow *shadow = group_shadow(draw)) seen |= show_blurred(group, shadow_blur(draw), shadow->offset, &shadow->color, area, frame);
    if (group_blur(draw) > 0) seen |= show_blurred(group, group_blur(draw), {}, nullptr, area, frame);
    else
        seen |= show_exactly(group, layer_ + 1, drawn, {{1, 0, 0, 0, static_cast<float>(-area.left), static_cast<float>(-area.top)}, 0,
                                                        show(draw, show_layer)}, frame);
    if (seen) start_pass(frame, layer_, layer_ + 1, false, everywhere);
    return seen;
}

bool Tiler::show_blurred(const Group &group, float amount, Vec2 offset, const Color *color, const Area &drawn, Frame &frame) {
    const Blur blur(amount);
    const BlurSteps steps = blur_steps(blur, drawn, group.shown, offset);
    return !steps.empty() && show_steps(group, blur, steps, offset, color, layer_ + 1, drawn, frame);
}

// Works out a blur in the two layers above the source, and shows it.
bool Tiler::show_steps(const Group &group, const Blur &blur, const BlurSteps &steps, Vec2 offset, const Color *color, int source, const Area &in_source,
                       Frame &frame) {
    const int first = source + 1, second = source + 2;
    Area at = in_source; // in smaller pixels after the first step
    Area result = in_source;
    const std::uint32_t step = blur_step | (steps.only_inside ? only_inside : 0);
    if (blur.radius > 0) {
        if (blur.factor > 1) {
            const Area &a = steps.small;
            add_step(first, source, a, {{static_cast<float>(blur.factor), 0, static_cast<float>(at.width()), static_cast<float>(at.height()),
                                         static_cast<float>(-at.left), static_cast<float>(-at.top)}, 0, step}, frame);
            source = first;
            at = a;
        }
        const float k = 1 / (2 * blur.sigma * blur.sigma);
        float sum = 0;
        for (int i = -blur.radius; i <= blur.radius; i++) sum += std::exp(static_cast<float>(-i * i) * k);
        const auto radius = static_cast<float>(blur.radius);
        const int between = source == first ? second : first;
        add_step(between, source, steps.across, {{k, 1 / sum, static_cast<float>(at.width()), radius, static_cast<float>(-at.left), static_cast<float>(-at.top)},
                                               1, step}, frame);
        at = steps.across;
        source = between == first ? second : first;
        add_step(source, between, steps.result, {{k, 1 / sum, static_cast<float>(at.height()), radius, static_cast<float>(-at.left), static_cast<float>(-at.top)},
                                               2, step}, frame);
        result = steps.result;
    }
    const Vec2 start = place_of_result(blur, result, offset);
    return show_exactly(group, source, reach_of_result(blur, result, offset),
                        {{1 / static_cast<float>(blur.factor), 0, 0, 0, start.x, start.y}, color ? to_pixel(*color) : 0,
                         show(*group.draw, show_layer | between_pixels | (color ? only_alpha : 0))}, frame);
}

// Shows a layer in the shape of the group, and nothing outside of that area.
bool Tiler::show_exactly(const Group &group, int source, const Area &area, Shape shape, Frame &frame) {
    limits_ = intersect(area, group.shown);
    if (limits_.empty()) return false;
    const std::size_t first = frame.tiles.size();
    start_pass(frame, layer_, source, false, limits_);
    frame.passes.back().replace = group.draw->kind == Scene::Draw::Kind::blur_behind;
    polygon(group.draw->rule, frame);
    if (frame.tiles.size() == first) return false;
    frame.shapes.push_back(shape);
    return true;
}

void Tiler::add_step(int layer, int source, const Area &area, const Shape &shape, Frame &frame) {
    start_pass(frame, layer, source, true, area);
    place_layer(frame, frame.passes.size() - 1, layer, area);
    frame.tiles.push_back({place_of(area.left, area.top), static_cast<std::uint32_t>(area.width()), 0, is_mask, area.height() << 16,
                           static_cast<std::uint32_t>(frame.shapes.size())});
    frame.shapes.push_back(shape);
}

// What these tiles cover.
Area Tiler::area_of(const Frame &frame, std::size_t first_tile, std::size_t last_tile) {
    Area all = {everywhere.right, everywhere.bottom, everywhere.left, everywhere.top};
    for (std::size_t i = first_tile; i < last_tile; i++) {
        const Tile &t = frame.tiles[i];
        const int x = left_of(t), y = top_of(t);
        all = {std::min(all.left, x), std::min(all.top, y), std::max(all.right, x + static_cast<int>(t.width)), std::max(all.bottom, y + height_of(t))};
    }
    return all;
}

void Tiler::pictures(Frame &frame) {
    if (!finished_) kept_.forget();
    finished_ = false;
    needs_.clear();
    for (const PictureUse &use : uses_) needs_[use.shading.image_id].image = use.shading.image;
    kept_.choose(needs_, frame.uploads);
    frame.kept_size = kept_.size();
    for (const PictureUse &use : uses_) {
        Shape &shape = frame.shapes[use.shape];
        const KeptPictures::Need &need = needs_[use.shading.image_id];
        shape.kind |= use.shading.alpha << 8 | (need.kept ? 8 : 0);
        if (need.kept) shape.color = need.place;
        else piece(use, frame);
    }
    uses_.clear();
}

// Adds what the tiles show of an image, unless the frame has it already.
void Tiler::piece(const PictureUse &use, Frame &frame) {
    const Shading &shading = use.shading;
    Shape &shape = frame.shapes[use.shape];
    const Area seen = intersect(area_of(frame, use.first_tile, use.last_tile), use.limits);
    // Where the corners of that are in the image, with the pixels around it.
    const Image &image = *shading.image;
    Vec2 low = {1e30f, 1e30f}, high = {-1e30f, -1e30f};
    for (int x : {seen.left, seen.right - 1})
        for (int y : {seen.top, seen.bottom - 1}) {
            Vec2 p = shading.map * Vec2{static_cast<float>(x), static_cast<float>(y)};
            low = {std::min(low.x, p.x), std::min(low.y, p.y)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y)};
        }
    auto limit = [](float v, int size) { return static_cast<int>(std::clamp(v, 0.0f, static_cast<float>(size - 1))); };
    Piece piece = {limit(low.x - 1, image.width), limit(low.y - 1, image.height),
                   limit(high.x + 2, image.width) + 1, limit(high.y + 2, image.height) + 1, 0};

    Used &used = images_[&image];
    auto found = std::find_if(used.pieces.begin(), used.pieces.end(), [&](const Piece &p) {
        return p.left <= piece.left && p.top <= piece.top && p.right >= piece.right && p.bottom >= piece.bottom;
    });
    if (found != used.pieces.end()) piece = *found;
    else {
        // If many pieces are needed, the whole image is less than all of them.
        if (used.pixels >= image.pixels.size() / 2 || image.pixels.size() <= 4096) piece = {0, 0, image.width, image.height, 0};
        piece.place = static_cast<std::uint32_t>(frame.data.size());
        auto columns = static_cast<std::size_t>(piece.right - piece.left), rows = static_cast<std::size_t>(piece.bottom - piece.top);
        frame.data.push_back(static_cast<std::uint32_t>(columns | rows << 16));
        for (int y = piece.top; y < piece.bottom; y++) {
            auto row = image.pixels.begin() + static_cast<std::ptrdiff_t>(y) * image.width;
            frame.data.insert(frame.data.end(), row + piece.left, row + piece.right);
        }
        used.pixels += columns * rows;
        used.pieces.push_back(piece);
    }
    shape.color = piece.place;
    shape.map[4] -= static_cast<float>(piece.left);
    shape.map[5] -= static_cast<float>(piece.top);
}

// Adds the tiles of what the polygon covers.
void Tiler::polygon(FillRule rule, Frame &frame) {
    if (!begin()) return;
    for (const Polylines::Contour &c : polygon_.contours) {
        Vec2 last = polygon_.points[c.end - 1];
        for (std::size_t i = c.begin; i < c.end; i++) {
            line(last, polygon_.points[i]);
            last = polygon_.points[i];
        }
    }
    finish(frame, rule);
}

// Adds the part of a mask at (x, y) that can be seen.
void Tiler::mask(Glyphs::Mask &mask, int x, int y, bool is_new, Frame &frame) {
    if (is_new) {
        mask.place = static_cast<std::uint32_t>(frame.data.size() * 4);
        frame.data.resize(frame.data.size() + (mask.alpha.size() + 3) / 4);
        std::memcpy(reinterpret_cast<std::uint8_t *>(frame.data.data()) + mask.place, mask.alpha.data(), mask.alpha.size());
    }
    int left = std::max(limits_.left - x, 0), top = std::max(limits_.top - y, 0);
    int right = std::min(mask.width, limits_.right - x), bottom = std::min(mask.height, limits_.bottom - y);
    if (left >= right || top >= bottom) return;
    frame.tiles.push_back({place_of(x + left, y + top), static_cast<std::uint32_t>(right - left),
                           mask.place + static_cast<std::uint32_t>(left + top * mask.width), is_mask,
                           mask.width | (bottom - top) << 16, static_cast<std::uint32_t>(frame.shapes.size())});
}

// Finds the cells that are needed; false if there are none.
bool Tiler::begin() {
    Vec2 low = polygon_.points[0], high = low;
    for (Vec2 p : polygon_.points) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y)};
    }
    const Area &l = limits_;
    if (high.x <= static_cast<float>(l.left) || high.y <= static_cast<float>(l.top) || low.x >= static_cast<float>(l.right) ||
        low.y >= static_cast<float>(l.bottom))
        return false;
    auto first = [](float v, int limit) { return divide_down(static_cast<int>(std::floor(std::max(v, static_cast<float>(limit)))), tile_size); };
    auto after = [](float v, int limit) { // the first tile that is not needed
        return divide_up(static_cast<int>(std::min(std::ceil(v), static_cast<float>(limit))), tile_size);
    };
    left_ = first(low.x, l.left), top_ = first(low.y, l.top);
    right_ = after(high.x, l.right), bottom_ = after(high.y, l.bottom);
    cells_.assign(static_cast<std::size_t>(right_ - left_) * static_cast<std::size_t>(bottom_ - top_), {});
    parts_.clear();
    return true;
}

// Nothing above or below the cells matters, so edges are cut off there. What is
// left of them still winds around everything to its right; a border of one
// more pixel makes sure that it is in the column before the first.
void Tiler::line(Vec2 a, Vec2 b) {
    double x0 = a.x, y0 = a.y, x1 = b.x, y1 = b.y, low = top_ * size - 1, high = bottom_ * size + 1;
    if (std::max(y0, y1) <= low || std::min(y0, y1) >= high) return;
    double slope = (x1 - x0) / (y1 - y0), from_x = x0, from_y = y0;
    auto cut = [&](double &x, double &y) {
        double border = std::clamp(y, low, high);
        if (border != y) x = from_x + (border - from_y) * slope, y = border;
    };
    cut(x0, y0);
    cut(x1, y1);
    clip_x(x0, y0, x1, y1);
}

void Tiler::clip_x(double x0, double y0, double x1, double y1) {
    double low = left_ * size - 1, high = right_ * size + 1;
    for (double border : {low, high})
        if (std::min(x0, x1) < border && std::max(x0, x1) > border) {
            double y = std::clamp(y0 + (border - x0) * (y1 - y0) / (x1 - x0), std::min(y0, y1), std::max(y0, y1));
            clip_x(x0, y0, border, y);
            clip_x(border, y, x1, y1);
            return;
        }
    if (std::max(x0, x1) <= low) walk(low, y0, low, y1);
    else if (std::min(x0, x1) < high) walk(x0, y0, x1, y1);
}

// Follows an edge from cell to cell. The steps are counted in advance and the
// next edge starts in the cell where this one ends, so the way around a contour
// is always closed: rounding can move an edge a little, but it cannot leave a
// wrong winding number in a whole row.
void Tiler::walk(double x0, double y0, double x1, double y1) {
    auto index = [](double v) { return static_cast<int>(std::floor(v / size)); };
    int x = index(x0), y = index(y0), end_x = index(x1), end_y = index(y1);
    int step_x = end_x > x ? 1 : -1, step_y = end_y > y ? 1 : -1;
    double dx = x1 - x0, dy = y1 - y0, at_x = x0, at_y = y0;
    while (x != end_x || y != end_y) {
        double border_x = (x + (step_x > 0)) * size, border_y = (y + (step_y > 0)) * size;
        bool sideways = y == end_y || (x != end_x && (border_x - x0) * std::fabs(dy) * step_x <=
                                                         (border_y - y0) * std::fabs(dx) * step_y);
        double next_x = border_x, next_y = border_y;
        if (sideways) next_y = std::clamp(y0 + (border_x - x0) * dy / dx, y * size, (y + 1) * size);
        else next_x = std::clamp(x0 + (border_y - y0) * dx / dy, x * size, (x + 1) * size);
        add(x, y, at_x, at_y, next_x, next_y);
        if (sideways) {
            // Below this place, the winding number at the left side of the right
            // cell is another one than at its corner. An edge along the side does that.
            int right = std::max(x, x + step_x);
            if (step_x > 0) add(right, y, border_x, (y + 1) * size, border_x, next_y);
            else add(right, y, border_x, next_y, border_x, (y + 1) * size);
            x += step_x;
        } else {
            // The edge is left of the corners of all cells further right.
            int below = std::max(y, y + step_y), right = std::max(x + 1, left_);
            if (row_exists(below) && right < right_) cell(right, below).change += step_y;
            y += step_y;
        }
        at_x = next_x, at_y = next_y;
    }
    add(x, y, at_x, at_y, x1, y1);
}

void Tiler::add(int x, int y, double x0, double y0, double x1, double y1) {
    if (y0 == y1 || !row_exists(y) || x < left_ || x >= right_) return;
    double left = x * size, top = y * size;
    Edge e = {static_cast<float>(x0 - left), static_cast<float>(y0 - top), static_cast<float>(x1 - left),
              static_cast<float>(y1 - top)};
    Cell &c = cell(x, y);
    c.count++;
    parts_.push_back({static_cast<std::size_t>(&c - cells_.data()), e});
}

void Tiler::finish(Frame &frame, FillRule rule) {
    auto shape = static_cast<std::uint32_t>(frame.shapes.size());
    auto first = static_cast<std::uint32_t>(frame.edges.size());
    for (int y = top_; y < bottom_; y++) {
        int winding = 0;
        bool full = false; // whether the last tile is, and can be extended
        for (int x = left_; x < right_; x++) {
            Cell &c = cell(x, y);
            winding += c.change;
            bool inside = rule == FillRule::evenodd ? winding & 1 : winding != 0;
            if (c.count == 0 && full && inside && frame.tiles.back().winding == winding) {
                frame.tiles.back().width += tile_size;
                continue;
            }
            full = c.count == 0 && inside;
            if (c.count == 0 && !inside) continue;
            c.next = first;
            frame.tiles.push_back({place_of(x * tile_size, y * tile_size), tile_size, first,
                                   c.count, winding, shape});
            first += c.count;
        }
    }
    frame.edges.resize(first);
    for (const Part &p : parts_) frame.edges[cells_[p.cell].next++] = p.edge;
}

} // namespace gesso::gpu

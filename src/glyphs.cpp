#include "glyphs.h"

namespace gesso {

static constexpr float largest_size = 48;     // of fonts, in pixels
static constexpr int largest_mask = 256;      // some fonts have huge glyphs even then
static constexpr std::size_t enough = 1 << 24; // bytes, before old masks are removed

bool Glyphs::can_draw(const Scene::Draw &draw) {
    if (!draw.text || draw.stroke) return false;
    const Affine &m = draw.transform;
    float size = draw.text->size, determinant = m.determinant() * size * size;
    // Of the four, at least two are not 0, so that this is the size on average.
    float squares = (m.a * m.a + m.b * m.b + m.c * m.c + m.d * m.d) / 2 * size * size;
    return determinant != 0 && std::isfinite(determinant) && squares <= largest_size * largest_size;
}

void Glyphs::begin_frame() {
    frame_++;
    // What no frame has used for long, such as the steps of an animation.
    std::erase_if(looks_, [&](const Look &look) {
        if (look.frame + 300 > frame_) return false;
        for (const auto &[key, mask] : look.masks) bytes_ -= mask.alpha.size();
        return true;
    });
    if (bytes_ < enough) return;
    for (Look &look : looks_)
        std::erase_if(look.masks, [&](const auto &entry) {
            if (entry.second.frame + 1 >= frame_) return false;
            bytes_ -= entry.second.alpha.size();
            return true;
        });
}

Glyphs::Look &Glyphs::find_look(const Font &font, const Matrix &matrix) {
    for (Look &look : looks_)
        if (look.matrix == matrix && look.font == font) {
            look.frame = frame_;
            return look;
        }
    looks_.push_back({font, matrix, frame_, {}});
    return looks_.back();
}

Glyphs::Mask Glyphs::make_mask(const Look &look, const Glyph &glyph, int x, int y) {
    const Matrix &m = look.matrix;
    Affine to = {m.a, m.b, m.c, m.d, static_cast<float>(x) / 4, static_cast<float>(y) / 4};
    Mask mask;
    if (!outline(Scene::Draw{{}, {}, to, FillRule::nonzero, {}, {}, Scene::Text{look.font, 1, {{glyph.id, {0, 0}, glyph.font}}}}, lines_, polygon_)) return mask;
    Vec2 low = polygon_.points[0], high = low;
    for (Vec2 p : polygon_.points) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y)};
    }
    if (std::fabs(low.x) > 1e4f || std::fabs(low.y) > 1e4f || high.x > 1e4f || high.y > 1e4f) return mask; // no real font has that
    mask.left = static_cast<int>(std::floor(low.x)), mask.top = static_cast<int>(std::floor(low.y));
    mask.width = static_cast<int>(std::ceil(high.x)) - mask.left, mask.height = static_cast<int>(std::ceil(high.y)) - mask.top;
    if (mask.width > largest_mask || mask.height > largest_mask) return mask;
    mask.alpha.resize(static_cast<std::size_t>(mask.width) * static_cast<std::size_t>(mask.height));
    bytes_ += mask.alpha.size();
    raster_.begin(mask.width, mask.height);
    raster_.lines(polygon_, {static_cast<float>(mask.left), static_cast<float>(mask.top)});
    raster_.finish(FillRule::nonzero, [&](int px, int py, int n, int alpha) {
        std::fill_n(mask.alpha.begin() + static_cast<std::ptrdiff_t>(py) * mask.width + px, n, static_cast<std::uint8_t>(alpha));
    });
    return mask;
}

} // namespace gesso

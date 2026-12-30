// Small letters, for every backend: what each one covers is worked out once and then kept
// for the next frames. That is done for places a quarter of a pixel apart.
#pragma once
#include "cpu/raster.h"
#include "flatten.h"
#include "gesso.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace gesso {

class Glyphs {
public:
    struct Mask {
        int left = 0, top = 0; // from the place of the glyph, rounded down
        int width = 0, height = 0;
        std::vector<std::uint8_t> alpha; // in rows; empty although there is a size if it is too large
        std::uint64_t frame = 0;         // the last one that drew it
        std::uint32_t place = 0;         // for the backend, while the frame lasts
    };

    void begin_frame();

    // Whether this is text that is small enough. The rest is better drawn as a path.
    static bool can_draw(const Scene::Draw &draw);

    // Calls draw_mask(mask, x, y, is_new) for the glyphs, with the place of the top left
    // corner of the mask, and is_new if it is the first time in this frame. For those that
    // have to be cut off by the clip, it calls draw_path(draw) with a draw for only them.
    template <class DrawMask, class DrawPath>
    void draw(const Scene::Draw &draw, const Area &seen, DrawMask draw_mask, DrawPath draw_path) {
        const Affine &m = draw.transform;
        const Scene::Text &text = *draw.text;
        Look &look = find_look(text.font, {m.a * text.size, m.b * text.size, m.c * text.size, m.d * text.size});
        for (const Glyph &glyph : text.glyphs) {
            Vec2 at = m * glyph.at;
            if (!(std::fabs(at.x) < 1e6f && std::fabs(at.y) < 1e6f)) continue;
            int x4 = static_cast<int>(std::floor(at.x * 4 + 0.5f)), y4 = static_cast<int>(std::floor(at.y * 4 + 0.5f));
            Mask &mask = find_mask(look, glyph, x4 & 3, y4 & 3);
            int x = (x4 >> 2) + mask.left, y = (y4 >> 2) + mask.top;
            if (x >= seen.right || y >= seen.bottom || x + mask.width <= seen.left || y + mask.height <= seen.top || !mask.width) continue;
            bool whole = !mask.alpha.empty();
            if (draw.clip) {
                Vec2 low = draw.clip->corner, high = low + draw.clip->size;
                float left = static_cast<float>(x), top = static_cast<float>(y);
                float right = static_cast<float>(x + mask.width), bottom = static_cast<float>(y + mask.height);
                if (left >= high.x || top >= high.y || right <= low.x || bottom <= low.y) continue;
                if (left < low.x || top < low.y || right > high.x || bottom > high.y) whole = false;
            }
            if (whole) {
                draw_mask(mask, x, y, mask.frame != frame_);
                mask.frame = frame_;
            } else draw_path(Scene::Draw{{}, {}, m, FillRule::nonzero, {}, draw.clip, Scene::Text{text.font, text.size, {glyph}}});
        }
    }

private:
    struct Matrix {
        float a, b, c, d;
        bool operator==(const Matrix &) const = default;
    };
    struct Look { // the glyphs of a font in one size and direction
        Font font;
        Matrix matrix; // for a font of size 1
        std::uint64_t frame;
        std::unordered_map<std::uint64_t, Mask> masks; // by glyph and quarters of pixels
    };

    Look &find_look(const Font &font, const Matrix &matrix);
    Mask &find_mask(Look &look, const Glyph &glyph, int x, int y) {
        std::uint64_t key = static_cast<std::uint64_t>(glyph.font) << 32 | static_cast<std::uint32_t>(glyph.id << 4 | x << 2 | y);
        auto found = look.masks.find(key);
        return found != look.masks.end() ? found->second : look.masks[key] = make_mask(look, glyph, x, y);
    }
    Mask make_mask(const Look &look, const Glyph &glyph, int x, int y);

    std::vector<Look> looks_;
    std::uint64_t frame_ = 0;
    std::size_t bytes_ = 0;
    cpu::Rasterizer raster_;
    Polylines lines_, polygon_;
};

} // namespace gesso

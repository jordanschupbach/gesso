// Glyphs in color, as emoji fonts have them. They become pictures.
#pragma once
#include "bytes.h"
#include "gesso.h"
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <tuple>

namespace gesso::font {

// Where a picture goes, for a glyph at (0, 0) and a font of size 1; y is down.
struct ColorPicture {
    Picture picture;
    Vec2 corner, size;
};

class ColorGlyphs {
public:
    struct Tables {
        Bytes colr, cpal; // outlines filled with colors or gradients
        Bytes cblc, cbdt; // PNG files in several sizes
        Bytes sbix;       // PNG or JPEG files
    };
    using AddOutline = std::function<void(int glyph, const Affine &to, Path &path)>;
    ColorGlyphs(const Tables &tables, int glyphs, float units, AddOutline outline)
        : t_(tables), glyphs_(glyphs), units_(units), outline_(std::move(outline)) {}

    explicit operator bool() const { return t_.colr || t_.cblc || t_.sbix; }
    bool has(int glyph) const;
    // The picture for a font of that many pixels: it can be larger, and also smaller if there is no
    // larger one. Parts of some glyphs have the color of the text. Several threads can call this.
    std::optional<ColorPicture> find(int glyph, float pixels, Color text) const;

private:
    struct Image { // a file in the font
        Bytes file;
        int ppem, x, y;  // from the origin to the corner, in pixels of the picture
        bool from_below; // to the lower left corner instead of the upper left one
    };
    std::optional<Image> find_bitmap(int glyph, float pixels) const;
    std::optional<Image> find_sbix(int glyph, float pixels) const;
    Bytes find_paint(int glyph) const; // COLR version 1
    bool find_clip(int glyph, Vec2 &a, Vec2 &b) const;
    int find_layers(int glyph) const;  // version 0: the index of the record, or -1
    std::optional<ColorPicture> draw(int glyph, float pixels, Color text, bool &uses_text) const;
    friend class ColorPainter;

    Tables t_;
    int glyphs_;
    float units_;
    AddOutline outline_;

    using Key = std::tuple<int, int, std::uint32_t>; // the glyph, its size and the color of the text
    mutable std::mutex mutex_;
    mutable std::map<Key, std::optional<ColorPicture>> made_;
    mutable std::map<int, bool> uses_text_;
    mutable std::size_t pixels_made_ = 0;
};

} // namespace gesso::font

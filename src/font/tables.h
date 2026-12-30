// The parts of a font file that text needs. Glyphs have numbers; lengths are in
// the font's own units, with y up.
#pragma once
#include "bytes.h"
#include "gesso.h"
#include "variation.h"
#include <utility>
#include <vector>

namespace gesso::font {

// The fonts in a file: 1, or more in a collection (.ttc); 0 if it is no font file.
int count(Bytes file);
// A table of the font at this index, such as "glyf"; empty if there is none.
Bytes table(Bytes file, int index, const char *tag);

// Which glyph stands for a character.
class CharacterMap {
public:
    CharacterMap() = default;
    explicit CharacterMap(Bytes cmap);
    int glyph(char32_t c) const; // 0 if there is none
    // Ranges of characters, in order. A few in them can lack a glyph.
    std::vector<std::pair<char32_t, char32_t>> ranges() const;

private:
    int lookup(std::uint32_t c) const;
    Bytes map_;
    bool symbol_ = false;
};

// Outlines of TrueType fonts, in the tables glyf and loca, and for variable ones gvar.
class TrueTypeOutlines {
public:
    TrueTypeOutlines() = default;
    TrueTypeOutlines(Bytes glyf, Bytes loca, Bytes hmtx, bool long_offsets, int glyphs, int metrics)
        : glyf_(glyf), loca_(loca), hmtx_(hmtx), long_(long_offsets), glyphs_(glyphs), metrics_(metrics) {}
    void vary(Bytes gvar, const Place &place) { gvar_ = gvar, place_ = place; }
    void add(int glyph, const Affine &to, Path &path) const;
    float advance(int glyph) const; // for fonts that do not have it anywhere else

private:
    struct Point {
        float x, y;
        bool on, last; // on the curve; the last one of its contour
    };
    struct Edges { float left = 0, right = 0; }; // from where the pen is before the glyph to where it is after it
    Bytes data(int glyph) const;
    void collect(int glyph, int depth, std::vector<Point> &points, Edges &edges) const;
    void collect_simple(Bytes d, int contours, std::vector<Point> &points) const;
    void collect_parts(Bytes d, int glyph, int depth, std::vector<Point> &points, Edges &edges) const;
    std::vector<Vec2> changes(int glyph, std::size_t n, const Point *points) const;
    Bytes glyf_, loca_, hmtx_, gvar_;
    Place place_;
    bool long_ = false;
    int glyphs_ = 0, metrics_ = 0;
};

// Outlines of OpenType fonts with cubic curves, in the table CFF or, for variable
// fonts, CFF2.
class CffOutlines {
public:
    CffOutlines() = default;
    CffOutlines(Bytes table, bool second, const Place &place = {});
    void add(int glyph, const Affine &to, Path &path) const;

    struct Index { // a list of pieces of data
        Bytes offsets, data;
        int count = 0, offset_size = 0;
        std::size_t end = 0; // where the list ends in the table
        Bytes operator[](int i) const;
    };

private:
    friend class Charstring;
    Index read_index(std::size_t at) const;
    Bytes table_;
    bool second_ = false;
    Index glyphs_, global_;
    std::vector<Index> local_;   // subroutines of each group of glyphs
    std::vector<int> variation_; // which data of the variation store the group begins with
    Bytes groups_;               // which group a glyph is in
    std::vector<std::vector<float>> factors_; // CFF2: how much each variation of the numbers in that data counts
    int group(int glyph) const;
};

// How much closer or further apart than usual two glyphs are, in fonts without GPOS.
class Kerning {
public:
    explicit Kerning(Bytes kern);
    int between(int left, int right) const;

private:
    std::vector<Bytes> tables_;
};

} // namespace gesso::font

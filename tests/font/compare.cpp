// Compares the shapes that gesso reads from fonts with FreeType: every character of every
// font in the given files.
#include "gesso.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H

using namespace gesso;

// A contour as numbers: the start, then the degree and the points of each segment.
// Lines without a length are left out, and the last segment ends at the start.
struct Contours {
    std::vector<std::vector<float>> all;
    Vec2 start, pen, before; // the last segment goes from before to pen
    bool last_is_line = false;
    void move(Vec2 p) { finish(); last_is_line = false; all.push_back({p.x, p.y}); start = pen = p; }
    void segment(float degree, std::initializer_list<Vec2> points) {
        Vec2 end = *(points.end() - 1);
        if (degree == 1 && end == pen) return;
        all.back().push_back(degree);
        last_is_line = degree == 1;
        for (Vec2 p : points) all.back().insert(all.back().end(), {p.x, p.y});
        before = pen;
        pen = end;
    }
    void finish() {
        if (all.empty()) return;
        // The line back to the start may be there or not. If it is short, rounding made it:
        // FreeType only has whole numbers here.
        auto near = [](Vec2 a, Vec2 b) { return std::fabs(a.x - b.x) <= 1 && std::fabs(a.y - b.y) <= 1; };
        std::vector<float> &c = all.back();
        if (!near(pen, start)) segment(1, {start});
        else if (c.size() >= 5 && last_is_line && near(before, start)) c.resize(c.size() - 3);
        if (all.back().size() <= 5) all.pop_back(); // a point, or a line at most
    }
};

static Contours ours(const Path &path) {
    Contours c;
    const Vec2 *p = path.points().data();
    for (Path::Verb v : path.verbs()) switch (v) {
        case Path::Verb::move: c.move(p[0]); p += 1; break;
        case Path::Verb::line: c.segment(1, {p[0]}); p += 1; break;
        case Path::Verb::quad: c.segment(2, {p[0], p[1]}); p += 2; break;
        case Path::Verb::cubic: c.segment(3, {p[0], p[1], p[2]}); p += 3; break;
        case Path::Verb::close: break;
        }
    c.finish();
    return c;
}

static Contours theirs(FT_Outline &outline) {
    auto at = [](const FT_Vector *v) { return Vec2{static_cast<float>(v->x), -static_cast<float>(v->y)}; };
    static auto convert = at;
    FT_Outline_Funcs f{};
    f.move_to = [](const FT_Vector *p, void *c) { static_cast<Contours *>(c)->move(convert(p)); return 0; };
    f.line_to = [](const FT_Vector *p, void *c) { static_cast<Contours *>(c)->segment(1, {convert(p)}); return 0; };
    f.conic_to = [](const FT_Vector *a, const FT_Vector *p, void *c) { static_cast<Contours *>(c)->segment(2, {convert(a), convert(p)}); return 0; };
    f.cubic_to = [](const FT_Vector *a, const FT_Vector *b, const FT_Vector *p, void *c) { static_cast<Contours *>(c)->segment(3, {convert(a), convert(b), convert(p)}); return 0; };
    Contours c;
    FT_Outline_Decompose(&outline, &f, &c);
    c.finish();
    return c;
}

// The bounds and the area of the points, and how much rounding can change the area.
struct Extent {
    float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;
    double area = 0, around = 0;
    explicit Extent(const Contours &contours) {
        for (const std::vector<float> &c : contours.all) {
            Vec2 start = {c[0], c[1]}, pen = start;
            auto to = [&](Vec2 p) {
                left = std::min(left, p.x), top = std::min(top, p.y), right = std::max(right, p.x), bottom = std::max(bottom, p.y);
                area += static_cast<double>(cross(pen, p)) / 2;
                around += static_cast<double>(std::hypot(p.x - pen.x, p.y - pen.y));
                pen = p;
            };
            for (std::size_t i = 2; i < c.size();)
                for (int n = static_cast<int>(c[i++]); n; n--, i += 2) to({c[i], c[i + 1]});
            to(start);
        }
    }
};

static bool alike(const Contours &a, const Contours &b) {
    bool same = a.all.size() == b.all.size();
    for (std::size_t i = 0; same && i < a.all.size(); i++) {
        same = a.all[i].size() == b.all[i].size();
        for (std::size_t k = 0; same && k < a.all[i].size(); k++) same = std::fabs(a.all[i][k] - b.all[i][k]) <= 2;
    }
    if (same) return true;
    // Rounding can make tiny segments vanish. Then the shape must still be the same.
    Extent x(a), y(b);
    return std::fabs(x.left - y.left) <= 2 && std::fabs(x.top - y.top) <= 2 && std::fabs(x.right - y.right) <= 2 &&
           std::fabs(x.bottom - y.bottom) <= 2 && std::fabs(x.area - y.area) <= x.around;
}

int main(int argc, char **argv) {
    FT_Library library;
    FT_Init_FreeType(&library);
    int fonts = 0, bad_fonts = 0;
    long characters = 0;
    for (int i = 1; i < argc; i++) for (int index = 0, count = 1; index < count; index++) {
        const std::string file = argv[i];
        FT_Face face;
        if (FT_New_Face(library, file.c_str(), index, &face)) continue;
        count = static_cast<int>(face->num_faces);
        if (!FT_IS_SCALABLE(face)) { FT_Done_Face(face); continue; }
        fonts++;
        int bad = 0, shown = 0;
        auto wrong = [&](const char *what, const std::string &where, double a, double b) {
            if (shown++ < 3) std::printf("%s #%d: %s of %s: %g instead of %g\n", file.c_str(), index, what, where.c_str(), a, b);
            bad++;
        };
        try {
            Font font = Font::load(file, index);
            // FreeType starts variable fonts where the file says, which may be a thin weight.
            std::vector<AxisValue> usual;
            for (const FontAxis &a : font.axes()) usual.push_back({a.name, a.usual});
            font = font.vary(usual);
            float em = static_cast<float>(face->units_per_EM);
            FT_UInt glyph;
            for (FT_ULong c = FT_Get_First_Char(face, &glyph); glyph; c = FT_Get_Next_Char(face, c, &glyph)) {
                char name[24];
                std::snprintf(name, sizeof name, "U+%04lX", c);
                if (FT_Load_Glyph(face, glyph, FT_LOAD_NO_SCALE)) continue;
                characters++;
                if (!font.has(static_cast<char32_t>(c))) wrong("presence", name, 0, 1);
                Contours a = ours(font.outline({static_cast<int>(glyph), {0, 0}}, em)), b = theirs(face->glyph->outline);
                if (!alike(a, b)) wrong("contours", name, static_cast<double>(a.all.size()), static_cast<double>(b.all.size()));
            }
        } catch (const std::exception &e) {
            wrong(e.what(), "the file", 0, 0);
        }
        if (bad) { bad_fonts++; std::printf("  %d differences in %s %s\n", bad, face->family_name, face->style_name); }
        FT_Done_Face(face);
    }
    FT_Done_FreeType(library);
    std::printf("%s: %d fonts, %ld characters; %d fonts differ\n", argc == 2 ? argv[1] : "all", fonts, characters, bad_fonts);
    return bad_fonts || !fonts;
}

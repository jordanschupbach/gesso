// Compares variable fonts with HarfBuzz in many places between their extremes: the outline and
// width of every glyph, and the height of lines. Arguments: fonts.
#include "font/face.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <harfbuzz/hb-ot.h>
#include <iterator>
#include <random>
#include <stdexcept>

using namespace gesso;

// The points of an outline, without lines that lead nowhere: closing a contour can add one.
struct Outline {
    std::vector<Vec2> points;
    Vec2 pen, start;
    void move(Vec2 p) { points.push_back(p); pen = start = p; }
    void line(Vec2 p) { if (std::fabs(p.x - pen.x) + std::fabs(p.y - pen.y) > 0.01f) points.push_back(p); pen = p; }
    void curve(Vec2 p) { points.push_back(p); pen = p; }
    void close() { line(start); }
};

static Outline ours(const font::Face &face, int glyph) {
    Path path;
    face.add_outline(glyph, {}, path);
    Outline o;
    const Vec2 *p = path.points().data();
    for (Path::Verb v : path.verbs()) switch (v) {
        case Path::Verb::move: o.move(*p++); break;
        case Path::Verb::line: o.line(*p++); break;
        case Path::Verb::cubic: o.curve(*p++); [[fallthrough]];
        case Path::Verb::quad: o.curve(*p++); o.curve(*p++); break;
        case Path::Verb::close: o.close(); break;
        }
    return o;
}

static hb_draw_funcs_t *drawing() {
    hb_draw_funcs_t *f = hb_draw_funcs_create();
    auto of = [](void *d) { return static_cast<Outline *>(d); };
    static auto to = of;
    hb_draw_funcs_set_move_to_func(f, [](hb_draw_funcs_t *, void *d, hb_draw_state_t *, float x, float y, void *) { to(d)->move({x, y}); }, nullptr, nullptr);
    hb_draw_funcs_set_line_to_func(f, [](hb_draw_funcs_t *, void *d, hb_draw_state_t *, float x, float y, void *) { to(d)->line({x, y}); }, nullptr, nullptr);
    hb_draw_funcs_set_quadratic_to_func(f, [](hb_draw_funcs_t *, void *d, hb_draw_state_t *, float a, float b, float x, float y, void *) { to(d)->curve({a, b}); to(d)->curve({x, y}); }, nullptr, nullptr);
    hb_draw_funcs_set_cubic_to_func(f, [](hb_draw_funcs_t *, void *d, hb_draw_state_t *, float a, float b, float c, float e, float x, float y, void *) {
        to(d)->curve({a, b}); to(d)->curve({c, e}); to(d)->curve({x, y}); }, nullptr, nullptr);
    hb_draw_funcs_set_close_path_func(f, [](hb_draw_funcs_t *, void *d, hb_draw_state_t *, void *) { to(d)->close(); }, nullptr, nullptr);
    return f;
}

int main(int argc, char **argv) {
    int failed = 0;
    hb_draw_funcs_t *funcs = drawing();
    for (int f = 1; f < argc; f++) {
        std::ifstream in(argv[f], std::ios::binary);
        auto file = std::make_shared<const std::vector<std::uint8_t>>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        const char *name = std::strrchr(argv[f], '/');
        if (font::table({file->data(), file->size()}, 0, "fvar").size == 0) continue;
        hb_blob_t *blob = hb_blob_create(reinterpret_cast<const char *>(file->data()), static_cast<unsigned>(file->size()), HB_MEMORY_MODE_READONLY, nullptr, nullptr);
        hb_face_t *face = hb_face_create(blob, 0);
        hb_font_t *theirs = hb_font_create(face);
        std::mt19937 random(1);
        long glyphs = 0;
        int bad = 0, shown = 0;
        double worst = 0;
        std::vector<font::Axis> axes = font::Face(file, 0).axes;
        const int places = 12;
        for (int k = 0; k < places; k++) {
            // The usual place, the extremes, and any in between.
            font::Settings settings;
            std::vector<hb_variation_t> variations;
            std::string where;
            for (const font::Axis &a : axes) {
                float v = k == 0 ? a.usual : k == 1 ? a.least : k == 2 ? a.most : a.least + (a.most - a.least) * static_cast<float>(random() % 1001) / 1000;
                settings.push_back({a.tag, v});
                variations.push_back({a.tag, v});
                where += " " + std::to_string(v).substr(0, 6);
            }
            font::Face mine(file, 0, settings);
            hb_font_set_variations(theirs, variations.data(), static_cast<unsigned>(variations.size()));
            auto fail = [&](int g, const char *what, double a, double b) {
                bad++;
                if (shown++ < 8) std::printf("  %s at%s: glyph %d, %s: %g instead of %g\n", name ? name + 1 : argv[f], where.c_str(), g, what, a, b);
            };
            hb_font_extents_t lines;
            hb_font_get_h_extents(theirs, &lines);
            if (mine.ascent != lines.ascender) fail(0, "ascent", mine.ascent, lines.ascender);
            if (-mine.descent != lines.descender) fail(0, "descent", -mine.descent, lines.descender);
            if (mine.gap != lines.line_gap) fail(0, "gap", mine.gap, lines.line_gap);
            const int step = mine.glyphs > 10000 ? 23 : 1; // of the fonts with very many, each time others
            for (int g = step > 1 ? k : 0; g < mine.glyphs; g += step, glyphs++) {
                if (int a = mine.advance(g), b = hb_font_get_glyph_h_advance(theirs, static_cast<unsigned>(g)); a != b) fail(g, "width", a, b);
                Outline a = ours(mine, g), b;
                hb_font_draw_glyph(theirs, static_cast<unsigned>(g), funcs, &b);
                if (a.points.size() != b.points.size()) { fail(g, "points", static_cast<double>(a.points.size()), static_cast<double>(b.points.size())); continue; }
                double off = 0;
                for (std::size_t i = 0; i < a.points.size(); i++) off = std::max({off, std::fabs(static_cast<double>(a.points[i].x - b.points[i].x)), std::fabs(static_cast<double>(a.points[i].y - b.points[i].y))});
                worst = std::max(worst, off);
                if (off > 0.05) fail(g, "units off", off, 0);
            }
        }
        std::printf("%s: %zu axes, %ld glyphs in %d places; off by at most %.4f units; %d wrong\n", name ? name + 1 : argv[f], axes.size(), glyphs, places, worst, bad);
        failed += bad;
        hb_font_destroy(theirs);
        hb_face_destroy(face);
        hb_blob_destroy(blob);
    }
    hb_draw_funcs_destroy(funcs);
    return failed != 0;
}

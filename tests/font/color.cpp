// Compares glyphs in color with HarfBuzz, for every one of the given fonts: pictures by their files
// and places, and painted outlines by their pixels.
#include "font/color.h"
#include "font/tables.h"
#include "formats.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <harfbuzz/hb-ot.h>
#include <harfbuzz/hb-raster.h>
#include <iterator>
#include <stdexcept>
#include <string>

using namespace gesso;

struct Difference {
    double mean = 0; // of all channels, from 0 to 255
    double inner = 0; // the same, but each pixel counts as the best of those around it, since edges can be off
    int spots = 0;    // pixels that are off by more than 40 even so
};

// Where HarfBuzz does not do what the format says: it draws circles with a negative radius, leaves
// out a glyph that is used again in the same one, and also sweeps between two equal angles.
static bool is_known(const char *name) {
    for (const char *known : {"radial_horizontal_gradient_extend_mode", "no_cycle_multi_colrglyph", "sweep_coincident_"}) if (!std::strncmp(name, known, std::strlen(known))) return true;
    return false;
}

static Difference compare(const Image &a, const Image &b) {
    auto off = [&](int x, int y) {
        std::uint32_t p = a.at(x, y), q = b.at(x, y);
        int most = 0;
        for (int shift = 0; shift < 32; shift += 8) most = std::max(most, std::abs(static_cast<int>(p >> shift & 255) - static_cast<int>(q >> shift & 255)));
        return most;
    };
    Difference d;
    for (int y = 0; y < a.height; y++)
        for (int x = 0; x < a.width; x++) {
            d.mean += off(x, y);
            if (x == 0 || y == 0 || x + 1 == a.width || y + 1 == a.height) continue;
            int least = 255;
            for (int k = 0; k < 9; k++) least = std::min(least, off(x + k % 3 - 1, y + k / 3 - 1));
            d.inner += least;
            d.spots += least > 40;
        }
    d.mean /= a.width * a.height, d.inner /= a.width * a.height;
    return d;
}

int main(int argc, char **argv) {
    int failed = 0, shown = 0;
    const char *save = std::getenv("SAVE"); // a folder for pictures of what differs
    for (int f = 1; f < argc; f++) {
        std::ifstream in(argv[f], std::ios::binary);
        std::vector<std::uint8_t> data{std::istreambuf_iterator<char>(in), {}};
        font::Bytes file = {data.data(), data.size()};
        auto table = [&](const char *t) { return font::table(file, 0, t); };
        font::Bytes cff = table("CFF "), cff2 = table("CFF2");
        const int glyphs = table("maxp").u16(4), units = table("head") ? table("head").u16(18) : 1000, metrics = std::min(table("hhea").u16(34), glyphs);
        const bool is_cff = cff || cff2;
        font::CffOutlines cubic;
        if (is_cff) cubic = font::CffOutlines(cff2 ? cff2 : cff, static_cast<bool>(cff2));
        font::TrueTypeOutlines quadratic(table("glyf"), table("loca"), table("hmtx"), table("head").u16(50) != 0, glyphs, metrics);
        font::ColorGlyphs::Tables tables = {table("COLR"), table("CPAL"), table("CBLC"), table("CBDT"), table("sbix")};
        font::ColorGlyphs color(tables, glyphs, static_cast<float>(units), [&](int g, const Affine &to, Path &path) {
            if (is_cff) cubic.add(g, to, path);
            else quadratic.add(g, to, path);
        });

        hb_blob_t *blob = hb_blob_create(reinterpret_cast<const char *>(data.data()), static_cast<unsigned>(data.size()), HB_MEMORY_MODE_READONLY, nullptr, nullptr);
        hb_face_t *face = hb_face_create(blob, 0);
        hb_font_t *theirs = hb_font_create(face);
        hb_raster_paint_t *paint = hb_raster_paint_create_or_fail();
        int pictures = 0, painted = 0, bad = 0, known = 0;
        double worst = 0, sum = 0;
        auto fail = [&](int g, const char *what) {
            bad++;
            if (shown++ < 40) std::printf("  glyph %d: %s\n", g, what);
        };
        for (int g = 0; g < glyphs; g++) {
            const unsigned glyph = static_cast<unsigned>(g);
            const bool outlines = hb_ot_color_glyph_has_paint(face, glyph) || hb_ot_color_glyph_get_layers(face, glyph, 0, nullptr, nullptr);
            if (!outlines) {
                hb_font_set_ppem(theirs, 100, 100);
                hb_blob_t *png = hb_ot_color_glyph_reference_png(theirs, glyph);
                unsigned length;
                const char *bytes = hb_blob_get_data(png, &length);
                std::optional<font::ColorPicture> ours = color.find(g, 100, {});
                if (length < 8 || std::memcmp(bytes, "\x89PNG", 4)) {
                    if (ours) fail(g, "should have no picture");
                } else if (pictures++; !ours) fail(g, "has no picture");
                else {
                    hb_glyph_extents_t e;
                    hb_font_get_glyph_extents(theirs, glyph, &e);
                    if (decode_png(std::vector<std::uint8_t>(bytes, bytes + length)).pixels != ours->picture.image().pixels) fail(g, "another picture");
                    auto near = [&](float a, int b) { return std::fabs(a * static_cast<float>(units) - static_cast<float>(b)) <= 1.01f; };
                    if (!near(ours->corner.x, e.x_bearing) || !near(ours->corner.y, -e.y_bearing) || !near(ours->size.x, e.width) || !near(ours->size.y, -e.height)) fail(g, "another place");
                }
                hb_blob_destroy(png);
                continue;
            }
            std::optional<font::ColorPicture> ours = color.find(g, 96, rgb(0x208040));
            char glyph_name[64] = "";
            hb_font_get_glyph_name(theirs, glyph, glyph_name, sizeof glyph_name);
            if (is_known(glyph_name)) { known++; continue; }
            if (!ours) ours = font::ColorPicture{Picture(Image(200, 200)), {-0.5f, -1.5f}, {2, 2}}; // there should be nothing
            painted++;
            const Image &image = ours->picture.image();
            const float pixels = static_cast<float>(image.width) / ours->size.x, scale = pixels / static_cast<float>(units);
            const int left = static_cast<int>(std::lround(ours->corner.x * pixels)), top = static_cast<int>(std::lround(ours->corner.y * pixels));
            hb_raster_paint_set_transform(paint, scale, 0, 0, scale, 0, 0);
            hb_raster_extents_t area = {left, -top - image.height, static_cast<unsigned>(image.width), static_cast<unsigned>(image.height), 0};
            hb_raster_paint_set_extents(paint, &area);
            hb_raster_paint_set_foreground(paint, HB_COLOR(0x40, 0x80, 0x20, 0xff));
            hb_raster_paint_glyph(paint, theirs, glyph);
            hb_raster_image_t *made = hb_raster_paint_render(paint);
            Image other(image.width, image.height);
            hb_raster_image_get_extents(made, &area);
            const std::uint8_t *from = hb_raster_image_get_buffer(made);
            for (int y = 0; y < image.height; y++) // from the bottom, and in the order b, g, r, a
                for (int x = 0; x < image.width; x++) {
                    const std::uint8_t *p = from + static_cast<unsigned>(image.height - 1 - y) * area.stride + 4 * x;
                    other.pixels[static_cast<std::size_t>(y * image.width + x)] = static_cast<std::uint32_t>(p[2] | p[1] << 8 | p[0] << 16) | static_cast<std::uint32_t>(p[3]) << 24;
                }
            hb_raster_image_destroy(made);
            Difference d = compare(image, other);
            worst = std::max(worst, d.mean), sum += d.mean;
            if (d.spots > 2 || d.inner > 2) {
                char text[100];
                std::snprintf(text, sizeof text, "%d x %d pixels: %.2f on average, %d spots", image.width, image.height, d.mean, d.spots);
                fail(g, text);
                if (save && shown < 40) {
                    image.save_png(std::string(save) + "/" + std::to_string(g) + "-gesso.png");
                    other.save_png(std::string(save) + "/" + std::to_string(g) + "-harfbuzz.png");
                }
            }
        }
        const char *name = std::strrchr(argv[f], '/');
        std::printf("%s: %d pictures, %d painted glyphs, %d wrong, %d left out; off by %.3f on average, at most %.2f\n", name ? name + 1 : argv[f], pictures, painted, bad, known, painted ? sum / painted : 0, worst);
        failed += bad;
        hb_raster_paint_destroy(paint);
        hb_font_destroy(theirs);
        hb_face_destroy(face);
        hb_blob_destroy(blob);
    }
    return failed != 0;
}

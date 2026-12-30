// Compares how gesso lays out text with HarfBuzz: glyph by glyph, with every place. Arguments:
// fonts, and files with one text per line. Texts with characters that a font lacks are left out.
#include "gesso.h"
#include "font/bidi.h"
#include "font/face.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <harfbuzz/hb-ot.h>
#include <iterator>
#include <random>
#include <sstream>
#include <string>

using namespace gesso::font;

static int texts = 0, failures = 0, shown = 0;
static std::vector<std::u32string> mistakes; // vowels written as two that are another one: see below

struct Spot { int glyph, x, y; };

// The glyphs that are drawn, and the width at the end.
static std::vector<Spot> places(const std::vector<Placed> &glyphs) {
    std::vector<Spot> all;
    int x = 0;
    for (const Placed &g : glyphs) {
        if (g.glyph >= 0) all.push_back({g.glyph, x + g.x, g.y});
        x += g.advance;
    }
    all.push_back({-1, x, 0});
    return all;
}

static void print(const char *who, const std::vector<Spot> &places) {
    std::printf("   %s:", who);
    for (const Spot &p : places) std::printf(" %d@%d,%d", p.glyph, p.x, p.y);
    std::printf("\n");
}

static void compare(hb_font_t *font, const Shaper &shaper, const CharacterMap &characters, const std::string &name, const std::string &text) {
    std::vector<Shaper::Letter> letters;
    std::u32string all;
    std::uint32_t script = 0;
    for (std::size_t at = 0; at < text.size();) {
        std::uint32_t begin = static_cast<std::uint32_t>(at);
        char32_t c = next_character(text, at);
        Character about = gesso::font::about(c);
        if (!characters.glyph(c) && !is_ignorable(c)) return;
        if (!script && about.script != tag("Zyyy") && about.script != tag("Zinh")) script = about.script;
        // Some vowels look like others with a sign. HarfBuzz puts a circle there to show the mistake.
        char32_t last = letters.empty() ? 0 : letters.back().character;
        if (c < 0xd80 && last && letters.back().about.role == Role::vowel && about.role == Role::matra) return;
        if (c == 0xc55 || last == 0xa72 || last == 0xa73 || (last == 0xac5 && c == 0xabe)) return;
        letters.push_back({c, begin, about});
        all += c;
    }
    for (const std::u32string &m : mistakes) if (all.find(m) != all.npos) return;
    if (!script) script = tag("Latn");
    bool left = runs_left(all);
    texts++;
    std::vector<Placed> out;
    shaper.shape(letters.data(), letters.size(), script, left, out);
    std::vector<Spot> ours = places(out), theirs;

    hb_buffer_t *buffer = hb_buffer_create();
    hb_buffer_add_utf32(buffer, reinterpret_cast<const std::uint32_t *>(all.data()), static_cast<int>(all.size()), 0, -1);
    hb_buffer_set_direction(buffer, left ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
    hb_buffer_set_script(buffer, hb_script_from_iso15924_tag(script));
    hb_buffer_set_language(buffer, hb_language_from_string("und", -1));
    hb_shape(font, buffer, nullptr, 0);
    unsigned n;
    hb_glyph_info_t *info = hb_buffer_get_glyph_infos(buffer, &n);
    hb_glyph_position_t *p = hb_buffer_get_glyph_positions(buffer, &n);
    int x = 0;
    for (unsigned i = 0; i < n; i++) {
        if (!p[i].x_advance && characters.glyph(' ') && static_cast<int>(info[i].codepoint) == characters.glyph(' ')) continue; // was an invisible character
        theirs.push_back({static_cast<int>(info[i].codepoint), x + p[i].x_offset, p[i].y_offset});
        x += p[i].x_advance;
    }
    theirs.push_back({-1, x, 0});
    hb_buffer_destroy(buffer);

    bool same = ours.size() == theirs.size();
    for (std::size_t i = 0; same && i < ours.size(); i++) same = ours[i].glyph == theirs[i].glyph && ours[i].x == theirs[i].x && ours[i].y == theirs[i].y;
    if (same) return;
    failures++;
    if (shown++ >= 6) return;
    std::printf("%s: %s\n   ", name.c_str(), text.c_str());
    for (char32_t c : all) std::printf(" %04X", static_cast<unsigned>(c));
    std::printf("\n");
    print("gesso   ", ours);
    print("HarfBuzz", theirs);
}

static std::string utf8(char32_t c) {
    auto byte = [](char32_t v) { return static_cast<char>(v); };
    if (c < 0x80) return {byte(c)};
    if (c < 0x800) return {byte(0xc0 | c >> 6), byte(0x80 | (c & 63))};
    if (c < 0x10000) return {byte(0xe0 | c >> 12), byte(0x80 | (c >> 6 & 63)), byte(0x80 | (c & 63))};
    return {byte(0xf0 | c >> 18), byte(0x80 | (c >> 12 & 63)), byte(0x80 | (c >> 6 & 63)), byte(0x80 | (c & 63))};
}

int main(int argc, char **argv) {
    std::vector<std::string> fonts, lines;
    for (int i = 1; i < argc; i++) {
        if (std::strstr(argv[i], "InvalidCluster")) {
            std::ifstream file(argv[i]);
            for (std::string line; std::getline(file, line);) {
                std::istringstream in(line.substr(0, line.find(';')));
                std::u32string sequence;
                for (std::string c; in >> c && c[0] != '#';) sequence += static_cast<char32_t>(std::stoul(c, nullptr, 16));
                if (sequence.size() > 1) mistakes.push_back(sequence);
            }
        } else if (std::strstr(argv[i], ".txt")) {
            std::ifstream file(argv[i]);
            for (std::string line; std::getline(file, line);) if (!line.empty()) lines.push_back(line);
        } else fonts.push_back(argv[i]);
    }
    int checked = 0, bad_fonts = 0, all_texts = 0;
    std::string name;
    std::vector<char> data;
    for (std::size_t f = 0, index = 0; f < fonts.size(); f++, index = 0) do {
        if (!index) {
            std::ifstream in(name = fonts[f], std::ios::binary);
            data.assign(std::istreambuf_iterator<char>(in), {});
        }
        auto file = std::make_shared<const std::vector<std::uint8_t>>(data.begin(), data.end());
        hb_blob_t *blob = hb_blob_create(data.data(), static_cast<unsigned>(data.size()), HB_MEMORY_MODE_READONLY, nullptr, nullptr);
        hb_face_t *face = hb_face_create(blob, static_cast<unsigned>(index));
        hb_font_t *font = hb_font_create(face);
        texts = failures = shown = 0;
        // Variable fonts in their usual place, at the extremes and in one between.
        std::mt19937 random(1);
        const bool varies = !Face(file, static_cast<int>(index)).axes.empty();
        for (int place = 0; place < (varies ? 4 : 1); place++) {
        Settings settings;
        std::vector<hb_variation_t> variations;
        for (const Axis &a : Face(file, static_cast<int>(index)).axes) {
            float v = place == 0 ? a.usual : place == 1 ? a.least : place == 2 ? a.most : a.least + (a.most - a.least) * static_cast<float>(random() % 1001) / 1000;
            settings.push_back({a.tag, v});
            variations.push_back({a.tag, v});
        }
        hb_font_set_variations(font, variations.data(), static_cast<unsigned>(variations.size()));
        const Face mine(file, static_cast<int>(index), settings);
        const Shaper &shaper = mine.shaper();
        const CharacterMap &characters = mine.characters;
        hb_set_t *all = hb_set_create();
        hb_face_collect_unicodes(face, all);
        for (hb_codepoint_t c = HB_SET_VALUE_INVALID, glyph; hb_set_next(all, &c);)
            if (hb_font_get_nominal_glyph(font, c, &glyph) && characters.glyph(c) != static_cast<int>(glyph)) {
                if (failures++ < 3) std::printf("%s: U+%04X is glyph %d instead of %u\n", name.c_str(), c, characters.glyph(c), glyph);
            }
        hb_set_destroy(all);
        for (const std::string &line : lines) compare(font, shaper, characters, name, line);
        // Random texts, of the characters of one script.
        std::map<std::uint32_t, std::vector<char32_t>> scripts; // those further on, with rules of their own
        for (char32_t c = 0xd80; c < 0x20000; c++)
            if (std::uint32_t s = about(c).script; characters.glyph(c) && s != tag("Zyyy") && s != tag("Zinh") && s != tag("Hani") && s != tag("Hang")) scripts[s].push_back(c);
        for (auto &[script, there] : scripts) {
            if (there.size() < 10) continue;
            std::vector<char32_t> marks, stackers;
            for (char32_t c : there) {
                Character a = about(c);
                if (a.is_mark()) marks.push_back(c);
                if (a.role == Role::virama || a.part == Part::H || a.part == Part::HVM || a.part == Part::IS || a.part == Part::Sk || a.part == Part::HN || a.part == Part::J) stackers.push_back(c);
            }
            auto one = [&](const std::vector<char32_t> &from) { return utf8(from[random() % from.size()]); };
            // Fonts for Duployan shorthand try tens of thousands of rules for a text.
            for (int i = 0; i < (script == tag("Dupl") ? 400 : varies ? 1500 : 5000); i++) {
                std::string text;
                for (std::size_t k = 0, n = 1 + random() % 9; k < n; k++) {
                    unsigned kind = random() % 32;
                    if (kind < 5 && !stackers.empty()) text += one(stackers);
                    else if (kind < 14 && !marks.empty()) text += one(marks);
                    else if (kind == 15) text += utf8(random() % 2 ? 0x200c : 0x200d);
                    else if (kind == 16) text += ' ';
                    else if (kind == 17) text += utf8(0x25cc);
                    else if (kind == 18) text += utf8(random() % 2 ? 0xfe00 : script == tag("Mong") ? 0x180b : 0x34f);
                    else text += one(there);
                }
                compare(font, shaper, characters, name, text);
            }
        }
        struct Range { char32_t first, last; };
        for (Range r : {Range{0x20, 0x7e}, Range{0xa0, 0x24f}, Range{0x370, 0x3ff}, Range{0x400, 0x4ff}, Range{0x5d0, 0x5ea}, Range{0x620, 0x6ff}, Range{0x620, 0x652}, Range{0x750, 0x77f},
                        Range{0x900, 0x97f}, Range{0x980, 0x9ff}, Range{0xa00, 0xa7f}, Range{0xa80, 0xaff}, Range{0xb00, 0xb7f}, Range{0xb80, 0xbff}, Range{0xc00, 0xc7f}, Range{0xc80, 0xcff}, Range{0xd00, 0xd7f}}) {
            std::vector<char32_t> there;
            for (char32_t c = r.first; c <= r.last; c++) if (characters.glyph(c)) there.push_back(c);
            if (there.size() < 10) continue;
            char32_t virama = 0;
            for (char32_t c : there) if (about(c).role == Role::virama) virama = c;
            for (int i = 0; i < (varies ? 700 : 2000); i++) {
                std::string text;
                for (std::size_t k = 0, n = 1 + random() % 8; k < n; k++) {
                    unsigned kind = random() % 16;
                    if (virama && kind < 5) text += utf8(virama);
                    else if (kind == 5) text += utf8(random() % 2 ? 0x200c : 0x200d);
                    else if (kind == 6) text += ' ';
                    else if (kind == 7 && characters.glyph(0x301)) text += utf8(r.first < 0x500 ? 0x300 + random() % 5 : 0x20);
                    else text += utf8(there[random() % there.size()]);
                }
                compare(font, shaper, characters, name, text);
            }
        }
        }
        if (failures) std::printf("%s #%zu: %d of %d texts differ\n", name.c_str(), index, failures, texts);
        bad_fonts += failures != 0;
        all_texts += texts;
        hb_font_destroy(font);
        hb_face_destroy(face);
        hb_blob_destroy(blob);
        checked++;
    } while (static_cast<int>(++index) < count({reinterpret_cast<const std::uint8_t *>(data.data()), data.size()}));
    std::printf("%s: %d fonts, %d texts; %d fonts differ\n", fonts.size() == 1 ? fonts[0].c_str() : "all", checked, all_texts, bad_fonts);
    return bad_fonts || !checked;
}

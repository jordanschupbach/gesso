// Fonts, tried with small ones that are made here. "make test-fonts" compares real
// ones with FreeType and HarfBuzz.
#include "gesso.h"
#include "test.h"
#include <algorithm>
#include <random>
#include <stdexcept>

using namespace gesso;

namespace {

struct Data {
    std::vector<std::uint8_t> bytes;
    Data &add(std::size_t size, std::initializer_list<int> numbers) { // of this many bytes each
        for (int v : numbers)
            for (std::size_t i = size; i-- > 0;) bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned>(v) >> 8 * i));
        return *this;
    }
    Data &add(const Data &d) { bytes.insert(bytes.end(), d.bytes.begin(), d.bytes.end()); return *this; }
    int size() const { return static_cast<int>(bytes.size()); }
};

struct Table {
    const char *tag;
    Data data;
};

std::vector<std::uint8_t> font_file(const std::vector<Table> &tables) {
    Data directory, all;
    directory.add(4, {0x10000}).add(2, {static_cast<int>(tables.size()), 0, 0, 0});
    int start = 12 + 16 * static_cast<int>(tables.size());
    for (const Table &t : tables) {
        for (int i = 0; i < 4; i++) directory.add(1, {t.tag[i]});
        directory.add(4, {0, start + all.size(), t.data.size()});
        all.add(t.data);
    }
    return directory.add(all).bytes;
}

// 1000 units; glyphs: 0 nothing known, 1 a box, 2 a round shape, 3 two boxes, 4 empty.
std::vector<Table> common_tables() {
    Data head, hhea, maxp, hmtx, cmap;
    head.add(2, {1, 0, 1, 0, 0, 0, 0, 0, 0, 1000}).add(4, {0, 0, 0, 0}).add(2, {0, 0, 0, 0, 0, 0, 0, 1, 0});
    hhea.add(2, {1, 0, 800, -200, 100, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3});
    maxp.add(4, {0x10000}).add(2, {5});
    hmtx.add(2, {500, 0, 700, 100, 600, 50, 100, 0}); // the last advance is for all that follow
    // space, A, o, Á; and for the longer list, U+1F600 too
    Data four, twelve;
    four.add(2, {4, 0, 0, 10, 0, 0, 0}).add(2, {32, 'A', 'o', 0xc1, 0xffff, 0}).add(2, {32, 'A', 'o', 0xc1, 0xffff});
    four.add(2, {4 - 32, 1 - 'A', 2 - 'o', 3 - 0xc1, 1}).add(2, {0, 0, 0, 0, 0});
    twelve.add(2, {12, 0}).add(4, {0, 0, 2, 'A', 'A', 1, 0x1f600, 0x1f601, 2});
    cmap.add(2, {0, 2, 3, 1}).add(4, {20}).add(2, {3, 10}).add(4, {20 + four.size()}).add(four).add(twelve);
    return {{"head", head}, {"hhea", hhea}, {"maxp", maxp}, {"hmtx", hmtx}, {"cmap", cmap}};
}

std::vector<std::uint8_t> truetype(bool long_map = false, std::vector<Table> more = {}) {
    std::vector<Table> tables = common_tables();
    if (!long_map) tables[4].data.bytes[3] = 1; // hides the longer list
    Data box, round, two, glyf, loca;
    box.add(2, {1, 100, 0, 600, 700, 3, 0}).add(1, {0x31, 0x21, 0x11, 0x21}).add(2, {100, 500, -500, 700});
    box.bytes[14] = 0x21; // x: a new number, y: the same as before
    round.add(2, {1, 0, 0, 400, 400, 3, 0}).add(1, {0x30, 0x20, 0x10, 0x20}).add(2, {400, -400, 400});
    two.add(2, {-1, 100, 0, 600, 1150, 0x23, 1, 0, 0, 0x0b, 1, 200, 800, 0x2000});
    loca.add(4, {0, 0});
    for (const Data *d : {&box, &round, &two}) { glyf.add(*d); loca.add(4, {glyf.size()}); }
    loca.add(4, {glyf.size()});
    tables.push_back({"glyf", glyf});
    tables.push_back({"loca", loca});
    tables.insert(tables.end(), more.begin(), more.end());
    return font_file(tables);
}

// The same box, drawn by a program, whose last line is in a subroutine.
std::vector<std::uint8_t> opentype() {
    auto number = [](int v) { return Data().add(1, {28}).add(2, {v}); };
    auto index = [](const std::vector<Data> &parts) {
        Data d, all;
        d.add(2, {static_cast<int>(parts.size())});
        if (parts.empty()) return d;
        d.add(1, {2}).add(2, {1});
        for (const Data &p : parts) d.add(2, {1 + all.add(p).size()});
        return d.add(all);
    };
    Data box, subroutine, curve;
    box.add(number(77)).add(number(100)).add(number(0)).add(1, {21}).add(number(500)).add(number(700)).add(1, {6}).add(number(-107)).add(1, {29, 14});
    subroutine.add(number(-500)).add(1, {6, 11});
    curve.add(number(0)).add(1, {22}).add(number(100)).add(number(50)).add(number(60)).add(number(70)).add(1, {31, 14});
    Data names = index({Data().add(1, {'T'})}), strings = index({}), subroutines = index({subroutine});
    Data empty = Data().add(1, {14}), glyphs = index({empty, box, curve, empty, empty});
    int before = 4 + names.size() + index({number(0).add(1, {17})}).size() + strings.size() + subroutines.size();
    Data cff;
    cff.add(1, {1, 0, 4, 2}).add(names).add(index({number(before).add(1, {17})})).add(strings).add(subroutines).add(glyphs);
    std::vector<Table> tables = common_tables();
    tables.push_back({"CFF ", cff});
    return font_file(tables);
}

std::string drawn(const Path &path) {
    std::string s;
    const Vec2 *p = path.points().data();
    for (Path::Verb v : path.verbs()) {
        s += "MLQCZ"[static_cast<int>(v)];
        const int points[] = {1, 1, 2, 3, 0};
        for (int i = 0; i < points[static_cast<int>(v)]; i++, p++) s += (i ? " " : "") + std::to_string(std::lround(p->x)) + "," + std::to_string(std::lround(p->y));
    }
    return s;
}

} // namespace

TEST(text_becomes_outlines) {
    Font font(truetype());
    CHECK_EQ(drawn(font.text("A", {10, 100}, 100)), "M20,100L70,100L70,30L20,30Z");
    // Without points on the curve, those in the middle are on it. The space on the left is in another table.
    CHECK_EQ(drawn(font.text("o", {0, 0}, 1000)), "M50,-200Q50,0 250,0Q450,0 450,-200Q450,-400 250,-400Q50,-400 50,-200Z");
    CHECK_EQ(drawn(font.text("\xc3\x81", {0, 0}, 1000)), "M100,0L600,0L600,-700L100,-700ZM250,-800L500,-800L500,-1150L250,-1150Z");
    CHECK_EQ(drawn(font.text(" ", {0, 0}, 100)), "");
    CHECK_EQ(drawn(Font(opentype()).text("A", {10, 100}, 100)), "M20,100L70,100L70,30L20,30Z");
    CHECK_EQ(drawn(Font(opentype()).text("\xf0\x9f\x98\x80", {0, 0}, 1000)), "M0,0C100,0 150,-60 150,-130Z");
}

TEST(text_is_placed_in_lines) {
    Font font(truetype());
    CHECK_NEAR(font.width("AA", 100), 140, 1e-3);
    CHECK_NEAR(font.width("A\nAo\nA", 100), 130, 1e-3);
    CHECK_NEAR(font.width("A\tA", 10), 7 + 4 * 6 + 7, 1e-3);
    CHECK_NEAR(font.width("", 100), 0, 0);
    CHECK_NEAR(font.ascent(10), 8, 1e-5);
    CHECK_NEAR(font.descent(10), 2, 1e-5);
    CHECK_NEAR(font.line_height(10), 11, 1e-5);
    CHECK_EQ(drawn(font.text("A\r\nAA", {0, 0}, 100)), "M10,0L60,0L60,-70L10,-70ZM10,110L60,110L60,40L10,40ZM80,110L130,110L130,40L80,40Z");
}

// The lines with a | after each.
static std::string broken(const Font &font, std::string_view text, float width) {
    std::string s;
    for (std::string_view line : font.lines(text, 10, width)) s += std::string(line) + "|";
    return s;
}

TEST(lines_are_broken_between_words) {
    Font font(truetype()); // A is 7 wide, o and a space 6, others 5
    CHECK_EQ(broken(font, "oo oo oo", 1000), "oo oo oo|");
    CHECK_EQ(broken(font, "oo oo oo", 30), "oo oo|oo|");
    CHECK_EQ(broken(font, "oo oo oo", 29.9f), "oo|oo|oo|");
    CHECK_EQ(broken(font, "oooo oo", 0), "oooo|oo|"); // words stay whole
    CHECK_EQ(broken(font, "oo  \too  ", 13), "oo|oo|");
    CHECK_EQ(broken(font, "  oo oo", 24), "  oo|oo|");
    CHECK_EQ(broken(font, "oo\n\r\noo oo\r\n", 13), "oo||oo|oo||");
    CHECK_EQ(broken(font, "", 10), "|");
    CHECK_EQ(broken(font, "   ", 10), "|");
}

TEST(lines_are_broken_without_spaces) {
    Font font(truetype());
    CHECK_EQ(broken(font, "oo-oo -oo", 17), "oo-|oo|-oo|"); // hyphens, within words
    CHECK_EQ(broken(font, "2026-12-28", 17), "2026-12-28|");
    CHECK_EQ(broken(font, "oo\u200boo", 13), "oo|oo|"); // may break here
    CHECK_EQ(broken(font, "oo\u00a0oo", 13), "oo\u00a0oo|"); // must not
    CHECK_EQ(broken(font, "\u4e00\u2060\u4e01", 5), "\u4e00\u2060\u4e01|");
    CHECK_EQ(broken(font, "\u4e00\u4e01\u4e02", 10), "\u4e00\u4e01|\u4e02|");
    CHECK_EQ(broken(font, "oo\u4e00oo", 12), "oo|\u4e00|oo|");
    CHECK_EQ(broken(font, "\u4e00\u4e01\u3002\u4e02", 10), "\u4e00|\u4e01\u3002|\u4e02|"); // a full stop
    CHECK_EQ(broken(font, "\u4e00\u300c\u4e01\u300d", 10), "\u4e00|\u300c\u4e01\u300d|"); // brackets
    CHECK_EQ(broken(font, "\u304b\u304b\u3099\ufe00\u304b", 9), "\u304b|\u304b\u3099|\u304b|"); // an accent
}

TEST(lines_are_broken_between_syllables) {
    Font font(truetype()); // these are 5 wide
    CHECK_EQ(broken(font, "\u0e01\u0e32\u0e40\u0e01\u0e01", 10), "\u0e01\u0e32|\u0e40\u0e01|\u0e01|"); // vowels stay with their letters
    CHECK_EQ(broken(font, "oo \u0e01\u0e01\u0e01", 20), "oo|\u0e01\u0e01\u0e01|"); // at spaces first
    CHECK_EQ(broken(font, "oo \u0e01\u0e01\u0e01 oo", 12), "oo|\u0e01\u0e01|\u0e01|oo|");
    CHECK_EQ(broken(font, "\u1000\u1004\u103a\u1000", 10), "\u1000\u1004\u103a|\u1000|");
    CHECK_EQ(broken(font, "\u1000\u1039\u1000", 5), "\u1000\u1039\u1000|");
    CHECK_EQ(broken(font, "\u1780\u17d2\u1780\u1780", 5), "\u1780\u17d2\u1780|\u1780|");
    CHECK_EQ(broken(font, "\u0f40\u0f0b\u0f41\u0f0b\u0f0d", 10), "\u0f40\u0f0b|\u0f41\u0f0b\u0f0d|"); // Tibetan has a sign for it
}

// So that a program can make a place as wide as text is, and it fits.
TEST(lines_fit_the_width_that_text_has) {
    Data kern; // like F. in some fonts, Ao ends before A does; and oA is closer
    kern.add(2, {0, 1, 0, 26, 1, 2, 0, 0, 0, 1, 2, -650, 2, 1, -80});
    Font font(truetype(false, {{"kern", kern}}));
    CHECK_NEAR(font.width("Ao", 100), 65, 1e-3);
    CHECK_NEAR(font.width("Ao\nA", 100), 70, 1e-3);
    CHECK_EQ(broken(font, "o Ao", 18.5f), "o Ao|");
    std::mt19937 random(1);
    for (int i = 0; i < 3000; i++) {
        std::string text;
        for (unsigned k = random() % 40; k; k--) text += "AAoo  -\n"[random() % 8];
        float size = 5 + static_cast<float>(random() % 1000) / 37, width = static_cast<float>(random() % 300);
        std::vector<std::string_view> lines = font.lines(text, size, width);
        std::string all, letters;
        float widest = 0;
        for (std::string_view line : lines) {
            widest = std::max(widest, font.width(line, size));
            for (char c : line) if (c != ' ') all += c;
        }
        for (char c : text) if (c != ' ' && c != '\n') letters += c;
        CHECK(all == letters);
        CHECK(font.lines(text, size, std::max(widest, font.width(text, size))).size() == 1 + static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n')));
        if (widest <= width) CHECK(font.lines(text, size, widest) == lines); // long words can be wider
    }
}

TEST(characters_are_found) {
    Font small(truetype()), large(truetype(true));
    CHECK(small.has('A') && small.has(' ') && small.has(0xc1) && !small.has('B') && !small.has(0x1f600) && !small.has(0x10041));
    CHECK(large.has('A') && large.has(0x1f600) && large.has(0x1f601) && !large.has(0x1f602) && !large.has('o'));
    CHECK_NEAR(large.width("\xf0\x9f\x98\x80", 100), 60, 1e-3);
    // Each invalid part is one unknown character, 50 wide; what follows is not lost.
    for (const char *text : {"\x80", "\xc3", "\xc0", "\xff", "\xf5"}) CHECK_NEAR(small.width(std::string(text) + "A", 100), 120, 1e-3);
    CHECK_NEAR(small.width("\xe0\x80\x80", 100), 150, 1e-3);     // longer than needed
    CHECK_NEAR(small.width("\xed\xa0\x80", 100), 150, 1e-3);     // half of a pair of UTF-16
    CHECK_NEAR(small.width("\xf4\x90\x80\x80", 100), 200, 1e-3); // above the last character
    CHECK_NEAR(small.width("\xe2\x82", 100), 50, 1e-3);          // cut off
}

TEST(pairs_are_kerned) {
    Data kern;
    kern.add(2, {0, 1, 0, 26, 1, 2, 0, 0, 0, 1, 1, -100, 1, 2, -50}); // A A, A o
    Font old(truetype(false, {{"kern", kern}}));
    CHECK_NEAR(old.width("AA", 100), 130, 1e-3);
    CHECK_NEAR(old.width("Ao", 100), 125, 1e-3);
    CHECK_NEAR(old.width("oA", 100), 130, 1e-3);
    CHECK_NEAR(old.width("A\nA", 100), 70, 1e-3);

    // The feature "kern" with two lookups: pairs of glyphs, then of classes.
    Data gpos, pairs, classes;
    pairs.add(2, {2, 0, 1, 8}).add(2, {1, 12, 4, 0, 1, 18}).add(2, {1, 1, 1}).add(2, {1, 1, -100}); // A A
    classes.add(2, {2, 0, 1, 8}).add(2, {2, 24, 4, 0, 30, 38, 2, 2, 0, 0, 0, -30}).add(2, {1, 1, 1}).add(2, {1, 1, 1, 1}).add(2, {2, 1, 2, 2, 1});
    gpos.add(2, {1, 0, 32 + pairs.size() + classes.size(), 10, 26}).add(2, {1}).add(4, {0x6b65726e}).add(2, {8, 0, 2, 0, 1}).add(2, {2, 6, 6 + pairs.size()}).add(pairs).add(classes);
    gpos.add(2, {1}).add(4, {0x44464c54}).add(2, {8, 4, 0, 0, 0xffff, 1, 0}); // the script DFLT has this feature
    Font font(truetype(false, {{"GPOS", gpos}, {"kern", kern}})); // the old table does not count then
    CHECK_NEAR(font.width("AA", 100), 130, 1e-3);
    CHECK_NEAR(font.width("Ao", 100), 127, 1e-3);
    CHECK_NEAR(font.width("oo", 100), 120, 1e-3);
}

// ---- text with lookups ----

namespace {

// Lookups by the features that they are for, with one subtable each.
struct Feature { const char *tag; int type; Data table; };

Data features(const char *script, const std::vector<Feature> &all) {
    Data scripts, list, records, tables, starts, lookups;
    int n = static_cast<int>(all.size());
    scripts.add(2, {1});
    for (int i = 0; i < 4; i++) scripts.add(1, {script[i]});
    scripts.add(2, {8, 4, 0, 0, 0xffff, n});
    list.add(2, {n});
    starts.add(2, {n});
    for (int i = 0; i < n; i++) {
        const Feature &f = all[static_cast<std::size_t>(i)];
        scripts.add(2, {i});
        for (int k = 0; k < 4; k++) list.add(1, {f.tag[k]});
        list.add(2, {2 + 6 * n + records.size()});
        records.add(2, {0, 1, i});
        starts.add(2, {2 + 2 * n + tables.size()});
        tables.add(2, {f.type, 0, 1, 8}).add(f.table);
    }
    return Data().add(2, {1, 0, 10, 10 + scripts.size(), 10 + scripts.size() + list.size() + records.size()}).add(scripts).add(list).add(records).add(starts).add(tables);
}

// Replaces each of these glyphs, which ascend, by another one.
Data replace(std::vector<std::pair<int, int>> glyphs) {
    int n = static_cast<int>(glyphs.size());
    Data d, coverage;
    d.add(2, {2, 6 + 2 * n, n});
    coverage.add(2, {1, n});
    for (auto [from, to] : glyphs) { d.add(2, {to}); coverage.add(2, {from}); }
    return d.add(coverage);
}

// Ligatures that begin with the same glyph: the glyph that they become, and the others.
Data ligatures(int first, std::vector<std::pair<int, std::vector<int>>> all) {
    int n = static_cast<int>(all.size());
    Data set, parts;
    set.add(2, {n});
    for (auto &[glyph, others] : all) {
        set.add(2, {2 + 2 * n + parts.size()});
        parts.add(2, {glyph, static_cast<int>(others.size()) + 1});
        for (int g : others) parts.add(2, {g});
    }
    return Data().add(2, {1, 8, 1, 14, 1, 1, first}).add(set).add(parts);
}

// The glyphs 1, 2, … are for these characters, and there are 20. All are 100 of 1000 units wide.
std::vector<std::uint8_t> font_for(const std::u32string &characters, Data gsub, Data gpos = {}) {
    Data head, hhea, maxp, hmtx, cmap, glyf, loca;
    head.add(2, {1, 0, 1, 0, 0, 0, 0, 0, 0, 1000}).add(4, {0, 0, 0, 0}).add(2, {0, 0, 0, 0, 0, 0, 0, 1, 0});
    hhea.add(2, {1, 0, 800, -200, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1});
    maxp.add(4, {0x10000}).add(2, {20});
    hmtx.add(2, {100, 0});
    std::vector<std::pair<int, int>> map;
    for (char32_t c : characters) map.push_back({static_cast<int>(c), static_cast<int>(map.size()) + 1});
    std::sort(map.begin(), map.end());
    int n = static_cast<int>(map.size());
    cmap.add(2, {0, 1, 3, 10}).add(4, {12}).add(2, {12, 0}).add(4, {16 + 12 * n, 0, n});
    for (auto [c, glyph] : map) cmap.add(4, {c, c, glyph});
    glyf.add(4, {0});
    for (int i = 0; i <= 20; i++) loca.add(4, {0});
    std::vector<Table> tables = {{"head", head}, {"hhea", hhea}, {"maxp", maxp}, {"hmtx", hmtx}, {"cmap", cmap}, {"glyf", glyf}, {"loca", loca}, {"GSUB", gsub}};
    if (gpos.size()) tables.push_back({"GPOS", gpos});
    return font_file(tables);
}

// f, f f i and f i become ligatures, and an a after an i another a.
std::vector<std::uint8_t> latin_font() {
    Data after_i; // with i before it, a takes the lookup 2
    after_i.add(2, {3, 1, 18, 1, 24, 0, 1, 0, 2}).add(2, {1, 1, 3}).add(2, {1, 1, 4});
    return font_for(U" fia\u0301", features("latn", {{"liga", 4, ligatures(2, {{8, {2, 3}}, {7, {3}}})}, {"calt", 6, after_i}, {"zero", 1, replace({{4, 9}})}}));
}

// Forms at the start, in the middle and at the end of words, lam with alef, and a mark above beh.
std::vector<std::uint8_t> arabic_font() {
    Data mark;
    mark.add(2, {1, 12, 18, 1, 24, 36}).add(2, {1, 1, 5}).add(2, {1, 1, 11}).add(2, {1, 0, 6, 1, 10, 0}).add(2, {1, 4, 1, 40, 700});
    return font_for(U" \u0627\u0628\u0644\u064e1a()", features("arab", {{"init", 1, replace({{3, 11}, {4, 14}})}, {"medi", 1, replace({{3, 12}, {4, 17}})}, {"fina", 1, replace({{2, 15}, {3, 13}})},
                    {"rlig", 4, ligatures(14, {{16, {15}}})}, {"liga", 4, ligatures(17, {{18, {15}}})}}), features("arab", {{"mark", 4, mark}}));
}

// ka, the vowel i, ra, virama, ssa, ta, and the circle for signs without a letter.
std::vector<std::uint8_t> hindi_font() {
    return font_for(U" \u0915\u093f\u0930\u094d\u0937\u0924\u25cc", features("dev2", {{"rphf", 4, ligatures(4, {{9, {5}}})}, {"akhn", 4, ligatures(2, {{10, {5, 6}}})}, {"half", 4, ligatures(7, {{11, {5}}})}}));
}

// ka, the sign for a letter below, ro, the vowels e and o, a circle.
std::vector<std::uint8_t> khmer_font() { return font_for(U" \u1780\u17d2\u179a\u17c1\u17c4\u25cc", features("khmr", {{"pref", 4, ligatures(3, {{8, {4}}})}})); }

// ka, the vowel e, a ra around the letter; nga with two signs becomes one above the next letter.
std::vector<std::uint8_t> burmese_font() {
    return font_for(U" \u1000\u1031\u103c\u1004\u103a\u1039\u25cc", features("mym2", {{"rphf", 4, ligatures(5, {{9, {6, 7}}})}}));
}

// ka, the vowels e, aa and o, a sign for no vowel, ra, a circle, a joiner.
std::vector<std::uint8_t> sinhala_font() {
    return font_for(U" \u0d9a\u0dd9\u0dcf\u0ddc\u0dca\u0dbb\u25cc\u200d", features("sinh", {{"rphf", 4, ligatures(7, {{10, {6, 9}}})}}));
}

// The glyphs of a line with their places.
std::string placed(const Font &font, std::string_view text, Direction direction = Direction::automatic) {
    std::string s;
    for (const Glyph &g : font.glyphs(text, {0, 0}, 1000, direction)) {
        s += (s.empty() ? "" : " ") + std::to_string(g.id) + "@" + std::to_string(std::lround(g.at.x));
        if (g.at.y != 0) s += "," + std::to_string(std::lround(g.at.y));
    }
    return s;
}

} // namespace

TEST(letters_become_ligatures) {
    Font font(latin_font());
    CHECK_EQ(placed(font, "fi"), "7@0");
    CHECK_EQ(placed(font, "ffif"), "8@0 2@100");
    CHECK_EQ(placed(font, "f\u200ci"), "2@0 3@100"); // unless a character asks for none
    CHECK_EQ(placed(font, "iaa"), "3@0 9@100 4@200");
    CHECK_EQ(placed(font, "a\u0301a"), "4@0 5@0 4@100"); // without a place for marks, they go back over the letter
    CHECK_NEAR(font.width("a\u0301fi", 1000), 200, 1e-3);
}

TEST(arabic_letters_join) {
    Font font(arabic_font());
    CHECK_EQ(placed(font, "\u0628\u0628\u0628"), "13@0 12@100 11@200");
    CHECK_EQ(placed(font, "\u0628"), "3@0");
    CHECK_EQ(placed(font, "\u0628\u200c\u0628"), "3@0 3@100");
    CHECK_EQ(placed(font, "\u0628\u200d"), "11@0");
    CHECK_EQ(placed(font, "\u0644\u0627"), "16@0");
    CHECK_EQ(placed(font, "\u0628\u0644\u0627"), "18@0 11@100");
    CHECK_EQ(placed(font, "\u0628\u064e\u0628"), "13@0 5@130,-700 11@100"); // a mark does not end the word
    CHECK_EQ(placed(font, "\u0627\u0628 \u0628"), "3@0 1@100 3@200 2@300");
}

TEST(text_can_run_both_ways) {
    Font font(arabic_font());
    CHECK_EQ(placed(font, "a \u0628(1)"), "7@0 1@100 8@200 6@300 9@400 3@500"); // brackets turn around
    CHECK_EQ(placed(font, "\u0628 a1"), "7@0 6@100 1@200 3@300");
    CHECK_EQ(placed(font, "\u0628 a1", Direction::left_to_right), "3@0 1@100 7@200 6@300");
    CHECK_EQ(placed(font, "a1 (", Direction::right_to_left), "9@0 1@100 7@200 6@300");
    CHECK_EQ(placed(font, "\u0628a\na\u0628"), "7@0 3@100 7@0,1000 3@100,1000"); // each line for itself
    CHECK(direction_of("(1) \u0628a") == Direction::right_to_left && direction_of("1 a\u0628") == Direction::left_to_right && direction_of("") == Direction::left_to_right);
    CHECK_EQ(broken(font, "\u0628\u0628 \u0628\u0628 \u0628", 4), "\u0628\u0628|\u0628\u0628 \u0628|");
}

TEST(syllables_are_put_in_order) {
    Font font(hindi_font());
    CHECK_EQ(placed(font, "\u0915\u093f"), "3@0 2@100"); // the vowel i stands before the letter
    CHECK_EQ(placed(font, "\u0930\u094d\u0915"), "2@0 9@100"); // ra becomes a hook on the next one
    CHECK_EQ(placed(font, "\u0930\u094d\u0915\u093f"), "3@0 2@100 9@200");
    CHECK_EQ(placed(font, "\u0915\u094d\u0937\u093f"), "3@0 10@100");
    CHECK_EQ(placed(font, "\u0924\u094d\u0915\u0915"), "11@0 2@100 2@200");
    CHECK_EQ(placed(font, "\u093f"), "3@0 8@100");
}

TEST(southeast_asian_syllables_are_put_in_order) {
    // ka, a tone, a ring, aa; the vowel am is the last two, with the tone between them.
    const char *kam = "\u0e01\u0e49\u0e33";
    Font thai(font_for(U" \u0e01\u0e49\u0e4d\u0e32", features("thai", {{"ccmp", 1, replace({{1, 1}})}})));
    CHECK_EQ(placed(thai, kam), "2@0 4@0 3@0 5@100");
    // Old fonts have a tone further to the left, for letters like pa.
    Font old(font_for(U" \u0e1b\u0e48\uf705\u0e01", {}));
    CHECK_EQ(placed(old, "\u0e1b\u0e48\u0e01"), "2@0 4@0 5@100");

    Font khmer(khmer_font());
    CHECK_EQ(placed(khmer, "\u1780\u17d2\u179a"), "8@0 2@100");
    CHECK_EQ(placed(khmer, "\u1780\u17c4"), "5@0 2@100 6@200"); // on both sides
    CHECK_EQ(placed(khmer, "\u1780\u17d2\u179a\u17c1"), "5@0 8@100 2@200");
    CHECK_EQ(placed(khmer, "\u17c1"), "5@0 7@100");

    Font burmese(burmese_font());
    CHECK_EQ(placed(burmese, "\u1000\u103c\u1031"), "3@0 4@100 2@200");
    CHECK_EQ(placed(burmese, "\u1004\u103a\u1039\u1000"), "2@0 9@100");
    CHECK_EQ(placed(burmese, "\u1031"), "3@0 8@100");

    Font sinhala(sinhala_font());
    CHECK_EQ(placed(sinhala, "\u0d9a\u0ddc"), "3@0 2@100 4@200");
    CHECK_EQ(placed(sinhala, "\u0dbb\u0dca\u200d\u0d9a"), "2@0 10@100");
    CHECK_EQ(placed(sinhala, "\u0dd9"), "3@0 8@100");
}

TEST(cursors_find_their_place) {
    auto stops = [](std::string_view text) {
        std::string s;
        for (std::size_t at : cursor_stops(text)) s += std::to_string(at) + " ";
        return s;
    };
    CHECK_EQ(stops(""), "0 ");
    CHECK_EQ(stops("a\u0301b"), "0 3 4 ");
    CHECK_EQ(stops("\u0915\u094d\u0937\u093f\u0915"), "0 12 15 ");
    CHECK_EQ(stops("\u1780\u17d2\u179a\u17c1\u1780"), "0 12 15 "); // a letter below another one
    CHECK_EQ(stops("\u1004\u103a\u1039\u1000\u1000\u103a"), "0 12 18 ");
    CHECK_EQ(stops("\ua98f\ua9c0\ua9b1"), "0 9 ");
    CHECK_EQ(stops("\u0d9a\u0dca\u200d\u0dbb\u0d9a\u0dca\u0dbb"), "0 12 18 21 "); // these only with a joiner
    CHECK_EQ(stops("\U0001f468\u200d\U0001f469a\U0001f1e9\U0001f1ea\U0001f1eb"), "0 11 12 20 24 "); // a family, flags

    Font latin(latin_font()), arabic(arabic_font()), hindi(hindi_font());
    for (std::size_t i = 0; i <= 4; i++) CHECK_NEAR(latin.cursor("fifi", i, 1000), 50 * static_cast<float>(i), 1e-3); // within ligatures
    CHECK_EQ(latin.byte_at("fifi", 60, 1000), 1u);
    CHECK_EQ(latin.byte_at("fifi", -5, 1000), 0u);
    CHECK_EQ(latin.byte_at("fifi", 500, 1000), 4u);
    CHECK_EQ(latin.byte_at("", 5, 1000), 0u);
    CHECK_NEAR(latin.cursor("", 0, 1000), 0, 0);

    const char *word = "\u0628\u0644\u0627"; // the last two are a ligature
    CHECK_NEAR(arabic.cursor(word, 0, 1000), 200, 1e-3);
    CHECK_NEAR(arabic.cursor(word, 2, 1000), 100, 1e-3);
    CHECK_NEAR(arabic.cursor(word, 4, 1000), 50, 1e-3);
    CHECK_NEAR(arabic.cursor(word, 6, 1000), 0, 1e-3);
    CHECK_EQ(arabic.byte_at(word, 160, 1000), 0u);
    CHECK_EQ(arabic.byte_at(word, 140, 1000), 2u);
    CHECK_EQ(arabic.byte_at(word, -1, 1000), 6u);

    const char *mixed = "\u0628 a1"; // ends at the left, though its last word runs to the right
    CHECK_NEAR(arabic.cursor(mixed, 5, 1000), 0, 0);
    CHECK_NEAR(arabic.cursor(mixed, 4, 1000), 100, 1e-3);
    CHECK_EQ(arabic.byte_at(mixed, -1, 1000), 5u);
    CHECK_EQ(arabic.byte_at(mixed, 401, 1000), 0u);

    std::vector<Font::Span> spans = arabic.selection("a \u0628(1)", 0, 4, 1000);
    CHECK_EQ(spans.size(), 2u);
    if (spans.size() == 2) CHECK(spans[0].left == 0 && std::lround(spans[0].right) == 200 && std::lround(spans[1].left) == 500 && std::lround(spans[1].right) == 600);
    CHECK_NEAR(hindi.cursor("\u0915\u093f\u0915", 6, 1000), 200, 1e-3);
    CHECK_EQ(hindi.byte_at("\u0915\u093f\u0915", 60, 1000), 0u);
}

namespace {

// Which font each glyph is from, and its number there.
std::string fonts_of(const Font &font, std::string_view text) {
    std::string s;
    for (const Glyph &g : font.glyphs(text, {0, 0}, 10)) s += std::to_string(g.font) + ":" + std::to_string(g.id) + " ";
    return s;
}

// Fonts whose glyphs are in color: the box is red with a round part in the color of the text, or
// goes from red to blue; or it is a green picture, 4 pixels wide, for a size of 10.
Data palette() { return Data().add(2, {0, 2, 1, 2}).add(4, {14}).add(2, {0}).add(1, {0, 0, 255, 255, 255, 0, 0, 255}); }

std::vector<std::uint8_t> layered() {
    Data colr = Data().add(2, {0, 1}).add(4, {14, 20}).add(2, {2, 1, 0, 2, 1, 0, 2, 0xffff});
    return truetype(true, {{"COLR", colr}, {"CPAL", palette()}});
}

std::vector<std::uint8_t> painted() {
    Data colr = Data().add(2, {1, 0}).add(4, {0, 0}).add(2, {0}).add(4, {34, 0, 0, 0, 0});
    colr.add(4, {1}).add(2, {2}).add(4, {10}).add(1, {10}).add(3, {6}).add(2, {1});                           // glyph 2: inside of glyph 1,
    colr.add(1, {4}).add(3, {16}).add(2, {100, 0, 600, 0, 100, 100}).add(1, {0}).add(2, {2, 0, 0, 0x4000, 0x4000, 1, 0x4000}); // a gradient
    return truetype(true, {{"COLR", colr}, {"CPAL", palette()}});
}

Data green_picture() {
    Data d;
    d.bytes = Image(4, 4, rgb(0x00ff00)).encode_png();
    return d;
}

std::vector<std::uint8_t> with_sbix() {
    // Glyph 0 has none, glyph 1 the picture, and glyph 2 the same.
    Data png = green_picture(), strike = Data().add(2, {10, 72});
    strike.add(4, {28, 28, 36 + png.size(), 46 + png.size(), 46 + png.size(), 46 + png.size()});
    strike.add(2, {1, 2}).add(1, {'p', 'n', 'g', ' '}).add(png).add(2, {0, 0}).add(1, {'d', 'u', 'p', 'e'}).add(2, {1});
    return truetype(true, {{"sbix", Data().add(2, {1, 1}).add(4, {1, 12}).add(strike)}});
}

std::vector<std::uint8_t> with_bitmaps() { // and no outlines at all
    Data png = green_picture(), cblc, cbdt;
    cblc.add(2, {3, 0}).add(4, {1, 56, 24, 1, 0, 0, 0, 0, 0, 0, 0}).add(2, {1, 1}).add(1, {10, 10, 32, 1});
    cblc.add(2, {1, 1}).add(4, {8}).add(2, {1, 17}).add(4, {4, 0, 9 + png.size()});
    cbdt.add(2, {3, 0}).add(1, {4, 4, 1, 6, 6}).add(4, {png.size()}).add(png);
    std::vector<Table> tables = common_tables();
    tables.push_back({"CBLC", cblc});
    tables.push_back({"CBDT", cbdt});
    return font_file(tables);
}

// The box gets wider with the weight, up to 200 units, and the place of what follows up to 100. Of
// the four points only two are said to move, and the others follow. With more, tables say that the
// next place moves by up to 300, and the lines too, and the middle weights are bolder.
std::vector<std::uint8_t> variable(bool more, int usual = 400) {
    Data fvar, gvar, change;
    fvar.add(2, {1, 0, 16, 2, 1, 20, 0, 0}).add(1, {'w', 'g', 'h', 't'}).add(4, {100 << 16, usual << 16, 900 << 16}).add(2, {0, 0});
    change.add(2, {1, 10, 13, 0xa000, 0x4000}).add(1, {3, 2, 0, 1, 4, 0x42}).add(2, {0, 200, 100}).add(1, {0x82});
    gvar.add(2, {1, 0, 1, 0}).add(4, {44}).add(2, {5, 1}).add(4, {44, 0, 0, change.size(), change.size(), change.size(), change.size()}).add(change);
    std::vector<Table> tables = {{"fvar", fvar}, {"gvar", gvar}};
    if (more) {
        Data store, hvar, mvar, avar;
        store.add(2, {1}).add(4, {12}).add(2, {1}).add(4, {22}).add(2, {1, 1, 0, 0x4000, 0x4000}).add(2, {5, 1, 1, 0, 0, 300, 0, 0, 0});
        hvar.add(2, {1, 0}).add(4, {20, 0, 0, 0}).add(store);
        mvar.add(2, {1, 0, 0, 8, 1, 20}).add(1, {'h', 'a', 's', 'c'}).add(2, {0, 1}).add(store);
        avar.add(2, {1, 0, 0, 1, 4, -0x4000, -0x4000, 0, 0, 0x2000, 0x4000, 0x4000, 0x4000});
        tables.insert(tables.end(), {{"HVAR", hvar}, {"MVAR", mvar}, {"avar", avar}});
    }
    return truetype(true, tables);
}

Image shown(const Font &font, std::string_view text, float size, Paint paint = rgb(0x0000ff)) {
    Scene scene;
    scene.text(font, text, {0, 80}, size, std::move(paint));
    Image image(100, 100, rgb(0xffffff));
    cpu_renderer()->render(scene, image);
    return image;
}

} // namespace

TEST(missing_letters_come_from_other_fonts) {
    Font latin(truetype()), arabic(arabic_font()), hindi(hindi_font());
    Font font = latin.with_fallback(arabic).with_fallback(hindi);
    CHECK_EQ(fonts_of(font, "Ao"), "0:1 0:2 ");
    CHECK_EQ(fonts_of(font, "A(o"), "0:1 1:8 0:2 ");
    CHECK_EQ(fonts_of(font, "A\u0915o"), "0:1 2:2 0:2 ");
    CHECK_EQ(fonts_of(font, "A\u4e00o"), "0:1 0:0 0:2 "); // no font has it
    CHECK(font.has('A') && font.has('(') && font.has(0x915) && !font.has(0x4e00) && !latin.has('('));
    CHECK(!(font == latin) && Font(font) == font);
    // Letters still join, and the numbers of fonts remain when they are chained.
    CHECK_EQ(fonts_of(font, "\u0628\u0628\u0628"), "1:13 1:12 1:11 ");
    CHECK_EQ(fonts_of(latin.with_fallback(arabic.with_fallback(hindi)), "(\u0915"), "1:8 2:2 ");
    CHECK_EQ(fonts_of(Font(opentype()).with_fallback(font), "(o"), "2:8 1:2 ");
    // A word is not divided between fonts if one has all of it; and an accent stays at its letter.
    Font some(font_for(U" \u0628a", {}));
    CHECK_EQ(fonts_of(some.with_fallback(arabic), "\u0628 \u0628\u0627"), "1:15 1:11 0:1 0:2 ");
    CHECK_EQ(fonts_of(some.with_fallback(Font(latin_font())), "aa\u0301"), "0:3 1:4 1:5 ");
    // Widths, breaks and cursors know about it.
    CHECK_EQ(font.width("A(o", 1000), latin.width("Ao", 1000) + 100);
    CHECK_EQ(font.lines("Ao ((( Ao", 1000, latin.width("Ao", 1000) + 1).size(), std::size_t{3});
    CHECK_EQ(font.cursor("A(o", 2, 1000), latin.width("A", 1000) + 100);
    CHECK(font.text("(A", {0, 0}, 10).points().size() == latin.text("A", {0, 0}, 10).points().size());
}

TEST(sizes_of_other_fonts_are_the_same) {
    std::vector<std::uint8_t> file = arabic_font(); // 2000 units instead of 1000: half as wide
    for (std::size_t i = 0; i + 4 < 200; i++) if (std::equal(file.begin() + static_cast<std::ptrdiff_t>(i), file.begin() + static_cast<std::ptrdiff_t>(i) + 4, "head")) {
        std::size_t at = static_cast<std::size_t>(file[i + 10] << 8 | file[i + 11]) + 18;
        file[at] = 2000 >> 8, file[at + 1] = 2000 & 255;
        break;
    }
    Font latin(truetype()), font = latin.with_fallback(Font(file));
    CHECK_EQ(font.width("A(o", 1000), latin.width("Ao", 1000) + 50);
}

TEST(the_system_font_shows_other_scripts_and_emoji) {
    Font font = Font::system(); // with those of GESSO_FONT here
    CHECK(font.has('a') && font.has(0x915) && font.has(0x1f680) && !font.has(0x10ffff));
    auto one = [&](std::string_view text) { // the font, if there is a single glyph
        std::vector<Glyph> glyphs = font.glyphs(text, {0, 0}, 10);
        return glyphs.size() == 1 && glyphs[0].id ? glyphs[0].font : -1;
    };
    const int emoji = one("\U0001f680");
    CHECK(emoji > 0);
    CHECK_EQ(one("\u2764"), 0); // a heart is text, unless a character says that it is an emoji
    CHECK_EQ(one("\u2764\ufe0f"), emoji);
    CHECK_EQ(one("\u2764\ufe0e"), 0);
    CHECK_EQ(one("\U0001f600"), emoji); // and here the other way around
    CHECK_EQ(one("\U0001f600\ufe0e"), 0);
    CHECK_EQ(one("1"), 0);
    CHECK_EQ(one("1\ufe0f\u20e3"), emoji);
    CHECK_EQ(one("\U0001f44d\U0001f3fd"), emoji);
    CHECK_EQ(one("\U0001f468\u200d\U0001f469\u200d\U0001f467\u200d\U0001f466"), emoji);
    CHECK_EQ(one("\U0001f1eb\U0001f1f7"), emoji);
    CHECK_EQ(font.glyphs("\U0001f1eb\U0001f1f7\U0001f1e9\U0001f1ea", {0, 0}, 10).size(), std::size_t{2});
    // The cursor does not go into one.
    CHECK_EQ(cursor_stops("\U0001f468\u200d\U0001f469a").size(), std::size_t{3});
    // What is chosen does not depend on what was asked before.
    Font other = Font::system();
    const std::string text = "a\u0915\u094d\u0937 \U0001f680 \u4e00";
    other.width("\U0001f680\u4e00", 10);
    CHECK_EQ(fonts_of(font, text), fonts_of(other, text));
}

TEST(glyphs_are_in_color) {
    const std::uint32_t white = 0xffffffff, red = 0xff0000ff, blue = 0xffff0000, green = 0xff00ff00;
    Image a = shown(Font(layered()), "A", 100); // 60 pixels wide and 70 high
    CHECK_EQ(a.at(50, 30), red);
    CHECK_EQ(a.at(20, 60), blue); // the color of the text
    CHECK_EQ(a.at(5, 30), white);
    CHECK_EQ(a.at(70, 30), white);
    Image half = shown(Font(layered()), "A", 100, rgb(0x00ff00, 0.5f));
    CHECK(half.at(50, 30) == 0xff7f7fff || half.at(50, 30) == 0xff8080ff);
    CHECK(half.at(20, 60) == 0xff7fff7f || half.at(20, 60) == 0xff80ff80);

    Image b = shown(Font(painted()), "\U0001f600", 100);
    CHECK((b.at(12, 50) & 255) > 240 && (b.at(57, 50) >> 16 & 255) > 240 && b.at(5, 50) == white);
    int middle = static_cast<int>(b.at(35, 50) & 255);
    CHECK(middle > 115 && middle < 140);
    CHECK((shown(Font(painted()), "\U0001f600", 1000).at(99, 50) & 255) > 200); // also when it is large

    for (const std::vector<std::uint8_t> &file : {with_sbix(), with_bitmaps()}) {
        Image c = shown(Font(file), "A", 50); // 5 times as large: from 5 to 25, and from 30 to 10 above the line
        CHECK_EQ(c.at(7, 52), green);
        CHECK_EQ(c.at(23, 68), green);
        CHECK(c.at(3, 60) == white && c.at(27, 60) == white && c.at(15, 47) == white && c.at(15, 72) == white);
    }
    CHECK_EQ(shown(Font(with_sbix()), "\U0001f600", 50).at(7, 52), green); // the same as another one
    // Only what is in color becomes a picture.
    Scene scene;
    scene.text(Font(truetype()).with_fallback(Font(layered())), "Ao\U0001f601", {0, 0}, 10, rgb(0));
    CHECK_EQ(scene.draws.size(), std::size_t{1});
    scene.text(Font(with_bitmaps()), "A", {0, 0}, 10, rgb(0));
    CHECK(scene.draws.size() == 2 && !scene.draws[1].text);
}

TEST(variable_fonts_change) {
    Font font(variable(false));
    auto box = [](const Font &f) { return drawn(f.text("A", {0, 0}, 1000)); };
    const std::string usual = box(Font(truetype(true)));
    CHECK_EQ(box(font), usual);
    CHECK_EQ(font.width("A", 1000), 700.0f);
    Font bold = font.vary({{"wght", 900}}), between = font.vary({{"wght", 650}});
    CHECK(box(bold) != usual && box(between) != box(bold));
    auto right = [](const Font &f) {
        const Path path = f.text("A", {0, 0}, 1000);
        float x = 0;
        for (Vec2 p : path.points()) x = std::max(x, p.x);
        return x;
    };
    CHECK_EQ(right(font), 600.0f);
    CHECK_EQ(right(between), 700.0f);
    CHECK_EQ(right(bold), 800.0f);
    CHECK_EQ(bold.width("A", 1000), 800.0f);
    CHECK_EQ(right(bold.vary({{"wght", 5000}})), 800.0f); // not further than it goes
    CHECK_EQ(box(font.vary({{"wght", 100}})), usual);     // which this font does not change
    CHECK_EQ(box(bold.vary({{"wdth", 50}, {"wght", 400}})), usual);
    CHECK(!(font == bold));

    std::vector<FontAxis> axes = bold.axes();
    CHECK(axes.size() == 1 && axes[0].name == "wght" && axes[0].least == 100 && axes[0].usual == 400 && axes[0].most == 900 && axes[0].now == 900);
    CHECK(Font(truetype()).axes().empty());
    CHECK_EQ(box(Font(truetype(true)).vary({{"wght", 900}})), usual);

    // Files whose usual weight is another one still start with the normal one.
    CHECK_EQ(Font(variable(false, 100)).axes()[0].now, 400.0f);
    CHECK_EQ(right(Font(variable(false, 100))), 675.0f); // 3 / 8 of the way

    Font more(variable(true));
    CHECK_EQ(more.vary({{"wght", 900}}).width("A", 1000), 1000.0f);
    CHECK_EQ(right(more.vary({{"wght", 650}})), 800.0f);
    CHECK_EQ(more.vary({{"wght", 900}}).ascent(1000), more.ascent(1000) + 300);
    // It keeps its other fonts.
    Font chain = font.with_fallback(Font(arabic_font()));
    CHECK_EQ(fonts_of(chain.vary({{"wght", 900}}), "A("), "0:1 1:8 ");
}

static bool refuses(const std::vector<std::uint8_t> &file, int index = 0) {
    try {
        Font font(file, index);
        return false;
    } catch (const std::runtime_error &) {
        return true;
    }
}

TEST(what_is_no_font_is_refused) {
    CHECK(refuses({}) && refuses({1, 2, 3}) && refuses(truetype(), 1) && refuses(truetype(), -1) && refuses(font_file(common_tables())));
    bool thrown = false;
    try { Font::load("no such file"); } catch (const std::runtime_error &e) { thrown = std::string(e.what()).find("no such file") != std::string::npos; }
    CHECK(thrown);
}

// With the sanitizers of "make test-gcc", this finds reads outside the file.
TEST(damaged_fonts_do_no_harm) {
    std::mt19937 random(1);
    std::size_t sum = 0;
    for (const std::vector<std::uint8_t> &good : {truetype(true), truetype(), opentype(), latin_font(), arabic_font(), hindi_font(), khmer_font(), burmese_font(), sinhala_font(), layered(), painted(), with_sbix(), with_bitmaps(), variable(false), variable(true)}) {
        auto use = [&](const std::vector<std::uint8_t> &file) {
            try {
                Font font = Font(file).vary({{"wght", 777}});
                for (const char *text : {"ffi ia", "\u0628\u064e\u0644\u0627 \u0628", "\u0930\u094d\u0915\u094d\u0937\u093f", "\u1780\u17d2\u179a\u17c4\u17c1", "\u1004\u103a\u1039\u1000\u103c\u1031", "\u0dbb\u0dca\u200d\u0d9a\u0ddc"}) sum += font.glyphs(text, {0, 0}, 10).size() + font.byte_at(text, 3, 10);
                Scene scene;
                scene.text(font, "Ao\U0001f600", {0, 0}, 10, rgb(0));
                sum += scene.draws.size();
                sum += font.text("AoA \xc3\x81o\xf0\x9f\x98\x80", {0, 0}, 10).points().size() + font.lines("AoA \xc3\x81o-o", 10, 12).size();
            } catch (const std::runtime_error &) {
            }
        };
        for (std::size_t n = 0; n < good.size(); n++) use({good.begin(), good.begin() + static_cast<std::ptrdiff_t>(n)});
        for (int i = 0; i < 2000; i++) {
            std::vector<std::uint8_t> bad = good;
            for (unsigned k = 0; k <= i % 4u; k++) bad[random() % bad.size()] = static_cast<std::uint8_t>(random());
            use(bad);
        }
    }
    CHECK(sum > 0);
}

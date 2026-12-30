// From characters to glyphs and their places: ligatures, letters that join, syllables whose
// parts change places, and text that runs to the left.
#pragma once
#include "layout.h"
#include "tables.h"
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string_view>

namespace gesso::font {

// How to lay out text of one script in one direction with a font.
struct Plan {
    // For scripts such as Arabic, Devanagari, or Tibetan and many others.
    enum class Way { plain, joining, syllables, khmer, burmese, universal };
    // What to do between two groups of lookups.
    enum class Then {
        nothing, find_syllables, reorder_first, reorder_last, reorder_khmer, find_burmese, reorder_burmese,
        find_universal, forget_replaced, found_reph, found_before_base, reorder_universal
    };
    struct Stage {
        std::vector<Step> steps;
        Then then = Then::nothing;
    };

    std::uint32_t script = 0;
    bool left = false;
    Way way = Way::plain;
    std::vector<Stage> substitutions;
    std::vector<Step> positions;
    bool kerning = false; // with the old table
    bool letters_join = false; // in some that are universal
    bool thai = false, old_thai = false; // or Lao; a font without rules for Thai

    // The bits of features that only some glyphs take.
    std::uint32_t mirrored = 0;
    std::uint32_t isolated = 0, final = 0, final2 = 0, final3 = 0, middle = 0, middle2 = 0, initial = 0;
    std::uint32_t reph = 0, before_base = 0, below = 0, above = 0, half = 0, after = 0, word_start = 0, after_ro = 0;

    // For syllables.
    enum class Reph { after_main, before_below, after_below, before_after, after_last } reph_place = Reph::before_after;
    bool old_rules = false; // of fonts from before 2005: the virama follows the consonant that it changes
    bool alone = true;      // whether lookups are only asked about glyphs without others around
    int virama = 0;         // glyph
    std::vector<int> reph_lookups, before_base_lookups, below_lookups, after_lookups, vattu_lookups;
};

// The order of the parts of syllables, in indic.cpp.
void find_syllables(Items &items);
void insert_circles(const Plan &plan, Items &items, int circle); // for marks on nothing
void reorder_first(const Layout &layout, const Plan &plan, Items &items);
void reorder_last(const Plan &plan, Items &items);

Item make_item(char32_t c, std::uint32_t at, const Character &about);

// A glyph in a line, in units of the font with y up. The advance leads to the next one.
struct Placed {
    int glyph; // -1: nothing to draw
    int x, y, advance;
    std::uint32_t cluster; // the byte where the characters begin that it is for
    bool left;             // these run to the left
    int font = 0;          // which font it is from, for text that needs several
};

struct Metrics { // of glyphs
    Bytes hmtx;
    int count = 0;
    std::function<int(int glyph)> varied = {}; // instead, for variable fonts
    int advance(int glyph) const {
        if (varied) return varied(glyph);
        return count ? hmtx.u16(4 * static_cast<std::size_t>(std::min(glyph, count - 1))) : 0;
    }
};

class Shaper {
public:
    Shaper(const CharacterMap &characters, const Metrics &metrics, int glyphs, int units, Bytes gdef, Bytes gsub, Bytes gpos, Bytes kern, const Place &place = {})
        : characters_(characters), metrics_(metrics), units_(units), layout_(gdef, gsub, gpos, glyphs, place), kerning_(kern) {}

    // The glyphs of characters of one script that run in one direction, from left to right.
    struct Letter {
        char32_t character;
        std::uint32_t at; // in the text
        Character about;
    };
    void shape(const Letter *letters, std::size_t count, std::uint32_t script, bool to_the_left, std::vector<Placed> &out) const;

private:
    const Plan &plan(std::uint32_t script, bool left) const;
    std::unique_ptr<Plan> make_plan(std::uint32_t script, bool left) const;
    std::vector<Item> find_glyphs(std::vector<Item> items, const Plan &plan) const;
    bool take_apart(char32_t c, const Plan &plan, bool least, const Item &from, std::vector<Item> &out) const;
    void add_character(Item item, const Plan &plan, bool least, bool whole, std::vector<Item> &out) const;
    void add_kerning(std::vector<Item> &items, bool left) const;

    CharacterMap characters_;
    Metrics metrics_;
    int units_;
    Layout layout_;
    Kerning kerning_;
    mutable std::mutex mutex_; // for:
    mutable std::map<std::uint64_t, std::unique_ptr<Plan>> plans_;
};

// The next character of text in UTF-8; what is not valid becomes U+FFFD.
char32_t next_character(std::string_view text, std::size_t &at);

// A line, taken apart into pieces of one script and one direction. Which way they run follows
// from the characters; the line itself runs to the left if so said.
struct Line {
    struct Run {
        std::size_t from, to; // letters
        std::uint32_t script;
        std::uint8_t level; // odd: to the left
        int font = 0;
    };
    std::vector<Shaper::Letter> letters;
    std::vector<Run> runs; // in the order of reading

    Line(std::string_view text, bool to_the_left);
    // Whether a letter continues what a reader sees as one with the letter before it.
    bool continues(std::size_t letter) const;
};

// Whether the letters of a script change with their neighbors, so that words should stay whole.
bool joins_words(std::uint32_t script);

} // namespace gesso::font

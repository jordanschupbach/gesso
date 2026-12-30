// Applies the tables GSUB and GPOS of OpenType fonts, which replace glyphs, such as f and i
// by a ligature, and move them, such as marks to their letters.
#pragma once
#include "bytes.h"
#include "unicode.h"
#include "variation.h"
#include <vector>

namespace gesso::font {

// The place of a glyph in a coverage table, or -1; and its class in a class table, or 0.
int covered(Bytes coverage, int glyph);
int class_of(Bytes classes, int glyph);

// A glyph on its way from characters to its place in a line.
struct Item {
    // What it is. Lookups can ignore the first three; the high byte is the kind of mark.
    enum : std::uint16_t { base = 2, ligature = 4, mark = 8, replaced = 16, ligated = 32, multiplied = 64 };
    enum : std::uint8_t { ignorable = 1, non_joiner = 2, joiner = 4, hidden = 8 };

    int glyph = 0;
    char32_t character = 0;
    std::uint32_t cluster = 0;  // where in the text the characters begin that it stands for
    std::uint32_t features = 0; // one bit for each feature that it takes
    std::uint32_t syllable = 0;
    std::uint16_t props = 0;
    std::uint8_t invisible = 0;
    Kind kind = Kind::other;
    std::uint8_t combining = 0;
    // Marks remember which component of which ligature they are on.
    std::uint8_t ligature_id = 0, component = 0, components = 0;
    Role role = Role::other;
    Slot slot = Slot::end;
    Part part = Part::O;
    // Where it goes, in the units of the font with y up.
    int advance = 0, x = 0, y = 0;
    int attached = 0; // to the glyph that is so far from here
    bool cursive = false;

    bool is(std::uint16_t p) const { return props & p; }
    bool is_ligature_only() const { return (props & (ligated | multiplied)) == ligated; }
    int component_count() const { return is(ligature) && is(ligated) ? components : 1; }
};

// A list of glyphs that is changed from its start to its end. There is a gap at the place of
// the last change, so that the rest need not move each time.
class Items {
public:
    std::size_t size() const { return all_.size() - hole_; }
    Item &operator[](std::size_t i) { return all_[i < gap_ ? i : i + hole_]; }
    const Item &operator[](std::size_t i) const { return all_[i < gap_ ? i : i + hole_]; }
    void add(const Item &item) { close(); all_.push_back(item); }
    void insert(std::size_t at, const Item &item);
    void erase(std::size_t at);
    std::vector<Item> &close(); // without the gap

    // All from here up to there get one cluster, with others of the clusters at both ends.
    void merge(std::size_t from, std::size_t to);

private:
    void move_gap(std::size_t to);
    std::vector<Item> all_;
    std::size_t gap_ = 0, hole_ = 0;
};

// Glyphs that a table may be about: fast to test, and only wrong in saying yes.
struct GlyphSet {
    std::uint64_t low = 0, middle = 0, high = 0;
    void add(int first, int last);
    bool has(int g) const { return low & bit(g) && middle & bit(g >> 4) && high & bit(g >> 9); }
    bool meets(const GlyphSet &o) const { return low & o.low && middle & o.middle && high & o.high; }
    static std::uint64_t bit(int i) { return std::uint64_t{1} << (i & 63); }
};

struct Lookup {
    struct Table { int type; Bytes data; GlyphSet glyphs; };
    int type = 0, flags = 0, marks = 0; // which glyphs to ignore, and which set of marks not to
    std::vector<Table> tables;
    GlyphSet glyphs; // that one of the tables may be about
};

// GSUB or GPOS.
struct LookupTable {
    std::vector<Lookup> lookups;
    Bytes scripts, features;
    Bytes other_features; // that take the place of some here, in variable fonts

    explicit operator bool() const { return !lookups.empty(); }
    // The first of these scripts that the table has, or a general one; 0 if there is none.
    std::uint32_t choose_script(const std::vector<std::uint32_t> &wanted) const;
    // The lookups of a feature for this script, and those that are always on; false if it has none.
    bool find(std::uint32_t script, std::uint32_t feature, std::vector<int> &lookups) const;
    bool find_required(std::uint32_t script, std::vector<int> &lookups) const;

private:
    Bytes language(std::uint32_t script) const;
    bool add_lookups(int feature, std::vector<int> &lookups) const;
};

struct Layout {
    Layout(Bytes gdef, Bytes gsub, Bytes gpos, int glyphs, const Place &place = {});

    LookupTable substitution, positioning;
    bool has_positioning = false; // the table is there, though perhaps empty
    bool has_classes = false; // else only characters tell what a mark is
    std::uint16_t props(int glyph) const { return glyph >= 0 && glyph < static_cast<int>(props_.size()) ? props_[static_cast<std::size_t>(glyph)] : std::uint16_t{0}; }
    bool in_mark_set(int set, int glyph) const { return covered(mark_sets_.from(mark_sets_.u32(4 + 4 * static_cast<std::size_t>(set))), glyph) >= 0; }

    // How a number of GPOS varies, which is said at an offset from the start of the part it is in.
    int change(Bytes part, int offset) const { return varies_ && offset ? change(part.from(static_cast<std::size_t>(offset))) : 0; }

private:
    int change(Bytes how) const;
    std::vector<std::uint16_t> props_;
    Bytes mark_sets_;
    bool varies_ = false;
    VariationStore variations_;
};

// How to apply a lookup.
struct Step {
    int lookup = 0;
    std::uint32_t features = 0;                       // to items with one of these
    bool past_non_joiner = true, past_joiner = true;  // as if these were not there
    bool in_syllable = false;                         // never across the end of one
};

class Applier {
public:
    Applier(const Layout &layout, Items &items, bool to_the_left) : layout_(layout), items_(items), left_(to_the_left) {}
    void substitute(const Step &step) { apply(layout_.substitution, step, false); }
    void position(const Step &step) { apply(layout_.positioning, step, true); }
    void finish_positions(); // moves glyphs with those that they are attached to

    // Would this lookup replace exactly these glyphs? With alone, not only between others.
    static bool would_replace(const Layout &layout, int lookup, const int *glyphs, int count, bool alone);

private:
    using Table = Lookup::Table;
    static constexpr std::size_t none = static_cast<std::size_t>(-1);
    static constexpr int longest = 64; // sequence that a lookup can be about
    struct Matched {
        std::size_t at[longest];
        int count = 0, components = 0;
        std::size_t end = 0;
    };
    struct Rule;

    void apply(const LookupTable &table, const Step &step, bool positioning);
    bool apply_here(const Lookup &lookup);
    bool apply_nested(int lookup);
    bool replace(const Table &t);
    bool move(const Table &t);
    bool replace_ligature(Bytes t, int place);
    bool replace_multiple(Bytes sequence);
    bool replace_reverse(Bytes t, int place);
    bool move_pair(Bytes t, int place);
    bool attach_cursive(Bytes t, int place);
    bool attach_mark(Bytes t, int place, int type);
    bool apply_context(Bytes t, int place, bool chained);
    bool apply_rule(const Rule &rule);
    void apply_records(Matched &m, Bytes records, int count);

    bool ignores(const Item &item, int flags) const;
    template <class Fits> std::size_t next(std::size_t from, int step, int flags, bool context, Fits fits);
    template <class Fits> bool match(int count, Fits fits, Matched &m);
    void set_glyph(Item &item, int glyph, std::uint16_t add, std::uint16_t guess = 0);
    void ligate(const Matched &m, int glyph);
    void adjust(Item &item, Bytes values, int format, Bytes parent);
    int x_of(Bytes anchor) const;
    int y_of(Bytes anchor) const;

    const Layout &layout_;
    Items &items_;
    bool left_;
    const LookupTable *table_ = nullptr;
    Step step_;
    bool positioning_ = false;
    int flags_ = 0, marks_ = 0, depth_ = 0;
    std::size_t at_ = 0;
    long budget_ = 0;           // of glyphs to look at: damaged fonts must not take forever
    std::size_t most_ = 0;      // glyphs that there can be
    std::uint8_t next_id_ = 0;  // for ligatures
};

} // namespace gesso::font

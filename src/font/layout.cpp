#include "layout.h"
#include <cmath>
#include <cstring>

namespace gesso::font {

static std::size_t index(int i) { return static_cast<std::size_t>(i); }

// ---- tables ----

int covered(Bytes coverage, int glyph) {
    int n = coverage.u16(2);
    std::uint32_t wanted = static_cast<std::uint32_t>(glyph);
    if (coverage.u16(0) == 1) return search(n, wanted, [&](int i) { return coverage.number(4 + 2 * index(i), 2); });
    int low = 0, high = n - 1;
    while (low <= high) { // ranges: first glyph, last glyph, place of the first
        int middle = (low + high) / 2;
        Bytes range = coverage.from(4 + 6 * index(middle));
        if (glyph < range.u16(0)) high = middle - 1;
        else if (glyph > range.u16(2)) low = middle + 1;
        else return range.u16(4) + glyph - range.u16(0);
    }
    return -1;
}

int class_of(Bytes classes, int glyph) {
    if (classes.u16(0) == 1) {
        int i = glyph - classes.u16(2);
        return i >= 0 && i < classes.u16(4) ? classes.u16(6 + 2 * index(i)) : 0;
    }
    int low = 0, high = classes.u16(2) - 1;
    while (low <= high) {
        int middle = (low + high) / 2;
        Bytes range = classes.from(4 + 6 * index(middle));
        if (glyph < range.u16(0)) high = middle - 1;
        else if (glyph > range.u16(2)) low = middle + 1;
        else return range.u16(4);
    }
    return 0;
}

void GlyphSet::add(int first, int last) {
    auto range = [](int a, int b) {
        if (b - a >= 63) return ~std::uint64_t{0};
        std::uint64_t bits = 0;
        for (int i = a; i <= b; i++) bits |= bit(i);
        return bits;
    };
    low |= range(first, last);
    middle |= range(first >> 4, last >> 4);
    high |= range(first >> 9, last >> 9);
}

static GlyphSet glyphs_of(Bytes coverage) {
    GlyphSet set;
    bool ranges = coverage.u16(0) != 1;
    std::size_t entry = ranges ? 6 : 2, n = std::min(index(coverage.u16(2)), coverage.size / entry);
    for (std::size_t i = 0; i < n; i++) {
        int first = coverage.u16(4 + entry * i);
        set.add(first, ranges ? std::max(first, coverage.u16(6 + entry * i)) : first);
    }
    return set;
}

// The features for this place: the first set of them whose conditions it meets.
static Bytes find_other_features(Bytes variations, const Place &place) {
    for (std::size_t i = 0, n = std::min(std::size_t{variations.u32(4)}, variations.size / 8); i < n; i++) {
        Bytes conditions = variations.u32(8 + 8 * i) ? variations.from(variations.u32(8 + 8 * i)) : Bytes{};
        bool met = true;
        for (std::size_t k = 0; k < index(conditions.u16(0)) && met; k++) {
            Bytes c = conditions.from(conditions.u32(2 + 4 * k));
            const float v = coordinate(place, index(c.u16(2))) * 16384;
            met = c.u16(0) == 1 && v >= static_cast<float>(c.i16(4)) && v <= static_cast<float>(c.i16(6));
        }
        if (met) return variations.u32(12 + 8 * i) ? variations.from(variations.u32(12 + 8 * i)) : Bytes{};
    }
    return {};
}

static LookupTable read_lookups(Bytes t, int extension, const Place &place) {
    LookupTable table;
    if (t.u16(0) != 1) return table;
    table.scripts = t.follow(4);
    table.features = t.follow(6);
    if (t.u16(2) >= 1 && t.u32(10)) table.other_features = find_other_features(t.from(t.u32(10)), place);
    Bytes list = t.follow(8);
    std::size_t limit = 100000; // of tables; more are only in damaged files, which name the same ones again and again
    for (std::size_t i = 0, n = std::min(index(list.u16(0)), list.size / 2); i < n; i++) {
        Bytes from = list.follow(2 + 2 * i);
        Lookup lookup;
        lookup.type = from.u16(0);
        lookup.flags = from.u16(2);
        std::size_t count = std::min(index(from.u16(4)), from.size / 2);
        if (lookup.flags & 16) lookup.marks = from.u16(6 + 2 * count);
        for (std::size_t k = 0; k < count && limit; k++, limit--) {
            Bytes data = from.follow(6 + 2 * k);
            int type = from.u16(0);
            if (type == extension) { type = data.u16(2); data = data.from(data.u32(4)); } // the real table is far away
            if (!data || type == extension) continue;
            // Contexts of the third format begin with the coverage of their first glyph.
            bool chained = extension == 7 ? type == 6 : type == 8, context = chained || (extension == 7 ? type == 5 : type == 7);
            Bytes coverage = data.follow(2);
            if (context && data.u16(0) == 3) coverage = data.follow(chained ? 6 + 2 * index(data.u16(2)) : 6);
            Lookup::Table entry = {type, data, glyphs_of(coverage)};
            lookup.type = type;
            lookup.glyphs.low |= entry.glyphs.low;
            lookup.glyphs.middle |= entry.glyphs.middle;
            lookup.glyphs.high |= entry.glyphs.high;
            lookup.tables.push_back(entry);
        }
        table.lookups.push_back(std::move(lookup));
    }
    return table;
}

Bytes LookupTable::language(std::uint32_t script) const {
    for (std::size_t i = 0, n = index(scripts.u16(0)); i < n && 2 + 6 * i < scripts.size; i++)
        if (scripts.u32(2 + 6 * i) == script) return scripts.follow(6 + 6 * i).follow(0);
    return {};
}

std::uint32_t LookupTable::choose_script(const std::vector<std::uint32_t> &wanted) const {
    auto has = [&](std::uint32_t script) {
        for (std::size_t i = 0, n = index(scripts.u16(0)); i < n && 2 + 6 * i < scripts.size; i++)
            if (scripts.u32(2 + 6 * i) == script) return true;
        return false;
    };
    for (std::uint32_t s : wanted) if (has(s)) return s;
    for (std::uint32_t s : {tag("DFLT"), tag("dflt"), tag("latn")}) if (has(s)) return s;
    return 0;
}

bool LookupTable::add_lookups(int feature, std::vector<int> &out) const {
    if (feature >= features.u16(0)) return false;
    Bytes list = features.follow(6 + 6 * index(feature));
    if (int i = search(other_features.u16(4), static_cast<std::uint32_t>(feature), [&](int k) { return other_features.number(6 + 6 * index(k), 2); }); i >= 0)
        list = other_features.from(other_features.u32(8 + 6 * index(i)));
    for (std::size_t i = 0, n = std::min(index(list.u16(2)), list.size / 2); i < n; i++)
        if (int l = list.u16(4 + 2 * i); index(l) < lookups.size()) out.push_back(l);
    return true;
}

bool LookupTable::find_required(std::uint32_t script, std::vector<int> &out) const {
    Bytes l = language(script);
    int required = l.u16(2);
    return l && required != 0xffff && add_lookups(required, out);
}

bool LookupTable::find(std::uint32_t script, std::uint32_t feature, std::vector<int> &out) const {
    Bytes l = language(script);
    for (std::size_t i = 0, n = std::min(index(l.u16(4)), l.size / 2); i < n; i++) {
        int f = l.u16(6 + 2 * i);
        if (f < features.u16(0) && features.u32(2 + 6 * index(f)) == feature) return add_lookups(f, out);
    }
    return false;
}

// Calls visit(first, last, class) for the ranges of a class table.
template <class Visit> static void each_class(Bytes classes, Visit visit) {
    bool ranges = classes.u16(0) != 1;
    std::size_t entry = ranges ? 6 : 2, start = ranges ? 4 : 6, n = std::min(index(classes.u16(ranges ? 2 : 4)), classes.size / entry);
    for (std::size_t i = 0; i < n; i++) {
        Bytes e = classes.from(start + entry * i);
        if (ranges) visit(e.u16(0), e.u16(2), e.u16(4));
        else visit(classes.u16(2) + static_cast<int>(i), classes.u16(2) + static_cast<int>(i), e.u16(0));
    }
}

int Layout::change(Bytes how) const {
    return how.u16(4) == 0x8000 ? static_cast<int>(std::round(variations_.change(how.u16(0), how.u16(2)))) : 0;
}

Layout::Layout(Bytes gdef, Bytes gsub, Bytes gpos, int glyphs, const Place &place)
    : substitution(read_lookups(gsub, 7, place)), positioning(read_lookups(gpos, 9, place)), props_(index(glyphs)) {
    if (!place.empty() && gdef.u16(2) >= 3 && gdef.u32(14)) {
        varies_ = true;
        variations_ = VariationStore(gdef.from(gdef.u32(14)), place);
    }
    Bytes classes = gdef.follow(4);
    has_classes = static_cast<bool>(classes);
    has_positioning = gpos.u16(0) != 0;
    if (gdef.u16(2) >= 2) mark_sets_ = gdef.follow(12);
    long limit = 1000000; // ranges must not overlap, but in damaged files they do
    each_class(classes, [&](int first, int last, int c) {
        for (int g = first; g <= std::min(last, glyphs - 1) && limit; g++, limit--) props_[index(g)] = static_cast<std::uint16_t>(c >= 1 && c <= 3 ? 1 << c : 0); // base, ligature, mark
    });
    each_class(gdef.follow(10), [&](int first, int last, int c) {
        for (int g = first; g <= std::min(last, glyphs - 1) && limit; g++, limit--)
            if (props_[index(g)] == Item::mark) props_[index(g)] = static_cast<std::uint16_t>(Item::mark | c << 8);
    });
}

// ---- items ----

void Items::move_gap(std::size_t to) {
    auto at = [&](std::size_t i) { return all_.begin() + static_cast<std::ptrdiff_t>(i); };
    if (hole_ && to < gap_) std::move_backward(at(to), at(gap_), at(gap_ + hole_));
    else if (hole_ && to > gap_) std::move(at(gap_ + hole_), at(to + hole_), at(gap_));
    gap_ = to;
}

void Items::insert(std::size_t at, const Item &item) {
    Item copy = item; // it can be one of these
    if (!hole_) {
        std::size_t room = 16 + size() / 4;
        all_.insert(all_.begin() + static_cast<std::ptrdiff_t>(at), room, Item{});
        gap_ = at;
        hole_ = room;
    }
    move_gap(at);
    all_[gap_++] = copy;
    hole_--;
}

void Items::erase(std::size_t at) {
    move_gap(at);
    hole_++;
}

std::vector<Item> &Items::close() {
    if (hole_) {
        move_gap(size());
        all_.resize(gap_);
        hole_ = 0;
    }
    return all_;
}

void Items::merge(std::size_t from, std::size_t to) {
    if (to - from < 2) return;
    std::uint32_t begin = (*this)[from].cluster, end = (*this)[to - 1].cluster, first = begin;
    for (std::size_t i = from; i < to; i++) first = std::min(first, (*this)[i].cluster);
    while (from && (*this)[from - 1].cluster == begin) from--;
    while (to < size() && (*this)[to].cluster == end) to++;
    for (std::size_t i = from; i < to; i++) (*this)[i].cluster = first;
}

// ---- applying lookups ----

void Applier::apply(const LookupTable &table, const Step &step, bool positioning) {
    const Lookup &lookup = table.lookups[index(step.lookup)];
    table_ = &table;
    step_ = step;
    positioning_ = positioning;
    flags_ = lookup.flags;
    marks_ = lookup.marks;
    if (!most_) {
        most_ = std::max<std::size_t>(64 * items_.size(), 16384);
        budget_ = 20000000 + 500000 * static_cast<long>(items_.size()); // some fonts do try thousands of rules for a letter
    }
    auto takes = [&](const Item &i) { return lookup.glyphs.has(i.glyph) && i.features & step_.features && !ignores(i, flags_); };
    if (!positioning && lookup.type == 8) { // this one goes from the end to the start
        for (at_ = items_.size(); at_-- && budget_ > 0;)
            if (takes(items_[at_])) apply_here(lookup);
        return;
    }
    for (at_ = 0; at_ < items_.size() && budget_ > 0;)
        if (!takes(items_[at_]) || !apply_here(lookup)) at_++;
    items_.close();
}

bool Applier::apply_here(const Lookup &lookup) {
    for (const Table &t : lookup.tables) {
        budget_--;
        if (t.glyphs.has(items_[at_].glyph) && (positioning_ ? move(t) : replace(t))) return true;
    }
    return false;
}

bool Applier::apply_nested(int number) {
    if (index(number) >= table_->lookups.size() || depth_ >= 16 || at_ >= items_.size() || budget_ <= 0) return false;
    const Lookup &lookup = table_->lookups[index(number)];
    int flags = flags_, marks = marks_;
    flags_ = lookup.flags;
    marks_ = lookup.marks;
    depth_++;
    bool done = apply_here(lookup);
    depth_--;
    flags_ = flags;
    marks_ = marks;
    return done;
}

bool Applier::ignores(const Item &item, int flags) const {
    if (item.props & flags & (Item::base | Item::ligature | Item::mark)) return true;
    if (!item.is(Item::mark)) return false;
    if (flags & 16) return !layout_.in_mark_set(marks_, item.glyph);
    return flags & 0xff00 && (flags & 0xff00) != (item.props & 0xff00);
}

// The next item in this direction that the lookup does not ignore, if it fits; else none.
// fits(item) is 1 for yes, 0 for no, and 2 if any will do.
template <class Fits> std::size_t Applier::next(std::size_t from, int step, int flags, bool context, Fits fits) {
    std::uint32_t syllable = !positioning_ && step_.in_syllable ? items_[at_].syllable : 0;
    for (std::size_t i = from + static_cast<std::size_t>(step); i < items_.size() && budget_ > 0; i += static_cast<std::size_t>(step)) {
        budget_--;
        const Item &item = items_[i];
        if (ignores(item, flags)) continue;
        // Invisible characters can be passed, but can also be what is looked for.
        bool passable = item.invisible & Item::ignorable && !item.is(Item::replaced) &&
                        (positioning_ || (context && step_.past_non_joiner) || !(item.invisible & Item::non_joiner)) &&
                        (context || step_.past_joiner || !(item.invisible & Item::joiner)) && (positioning_ || !(item.invisible & Item::hidden));
        bool allowed = (context || item.features & step_.features) && (!syllable || syllable == item.syllable);
        int fit = allowed ? fits(item) : 0;
        if (fit == 1 || (fit == 2 && !passable)) return i;
        if (!passable) return none;
    }
    return none;
}

// Finds count items from the current one on; fits(item, i) says if one can be the i-th.
template <class Fits> bool Applier::match(int count, Fits fits, Matched &m) {
    if (count < 1 || count > longest) return false;
    const Item &first = items_[at_];
    m.count = count;
    m.at[0] = at_;
    m.components = first.component_count();
    bool base_checked = false, base_ignored = false;
    for (int i = 1; i < count; i++) {
        std::size_t found = next(m.at[i - 1], 1, flags_, false, [&](const Item &item) { return fits(item, i) ? 1 : 0; });
        if (found == none) return false;
        m.at[i] = found;
        const Item &item = items_[found];
        // Marks on different components of a ligature do not come together, unless the
        // lookup ignores that ligature.
        if (first.ligature_id && first.component) {
            if (first.ligature_id != item.ligature_id || first.component != item.component) {
                if (!base_checked) {
                    base_checked = true;
                    for (std::size_t k = at_; k-- && items_[k].ligature_id == first.ligature_id;)
                        if (!items_[k].component) { base_ignored = ignores(items_[k], flags_); break; }
                }
                if (!base_ignored) return false;
            }
        } else if (item.ligature_id && item.component && item.ligature_id != first.ligature_id) return false;
        m.components += item.is(Item::multiplied) && item.component ? 0 : item.component_count();
    }
    m.end = m.at[count - 1] + 1;
    return true;
}

void Applier::set_glyph(Item &item, int glyph, std::uint16_t add, std::uint16_t guess) {
    std::uint16_t kept = item.props & (Item::replaced | Item::ligated | Item::multiplied);
    if (add & Item::ligated) kept &= static_cast<std::uint16_t>(~Item::multiplied);
    std::uint16_t what = layout_.has_classes ? layout_.props(glyph) : guess ? guess : item.props & static_cast<std::uint16_t>(~kept);
    item.props = static_cast<std::uint16_t>(what | kept | add | Item::replaced);
    item.glyph = glyph;
}

// ---- GSUB ----

bool Applier::replace(const Table &t) {
    if (t.type == 5 || t.type == 6) return apply_context(t.data, 0, t.type == 6);
    Item &item = items_[at_];
    int place = covered(t.data.follow(2), item.glyph);
    if (place < 0) return false;
    switch (t.type) {
    case 1:
        if (t.data.u16(0) == 2 && place >= t.data.u16(4)) return false;
        set_glyph(item, t.data.u16(0) == 1 ? (item.glyph + t.data.u16(4)) & 0xffff : t.data.u16(6 + 2 * index(place)), 0);
        at_++;
        return true;
    case 2: return place < t.data.u16(4) && replace_multiple(t.data.follow(6 + 2 * index(place)));
    case 3: { // a choice: the first one
        Bytes set = place < t.data.u16(4) ? t.data.follow(6 + 2 * index(place)) : Bytes{};
        if (!set.u16(0)) return false;
        set_glyph(item, set.u16(2), 0);
        at_++;
        return true;
    }
    case 4: return replace_ligature(t.data, place);
    case 8: return !depth_ && replace_reverse(t.data, place);
    default: return false;
    }
}

bool Applier::replace_multiple(Bytes sequence) {
    int count = sequence.u16(0);
    if (!sequence || items_.size() + index(count) > most_) return false;
    if (count == 0) { items_.erase(at_); return true; }
    if (count == 1) { set_glyph(items_[at_++], sequence.u16(2), 0); return true; }
    Item item = items_[at_];
    items_.erase(at_);
    for (int i = 0; i < count; i++) {
        Item part = item;
        if (!part.ligature_id) part.component = static_cast<std::uint8_t>(std::min(i, 255));
        set_glyph(part, sequence.u16(2 + 2 * index(i)), Item::multiplied, item.is(Item::ligature) ? Item::base : 0);
        items_.insert(at_++, part);
    }
    return true;
}

bool Applier::replace_ligature(Bytes t, int place) {
    Bytes set = place < t.u16(4) ? t.follow(6 + 2 * index(place)) : Bytes{};
    for (int i = 0, n = set.u16(0); i < n && budget_ > 0; i++, budget_--) {
        Bytes ligature = set.follow(2 + 2 * index(i));
        Matched m;
        if (!match(ligature.u16(2), [&](const Item &item, int k) { return item.glyph == ligature.u16(2 + 2 * index(k)); }, m)) continue;
        if (m.count == 1) set_glyph(items_[at_++], ligature.u16(0), 0);
        else ligate(m, ligature.u16(0));
        return true;
    }
    return false;
}

// Puts a ligature in the place of these items. Marks between them stay, and remember which
// component they are on, also if some of the components are ligatures themselves.
void Applier::ligate(const Matched &m, int glyph) {
    items_.merge(at_, m.end);
    bool marks = true; // all after the first one
    for (int i = 1; i < m.count; i++) marks &= items_[m.at[i]].is(Item::mark);
    Item &first = items_[at_];
    bool of_marks = marks && first.is(Item::mark), real = !of_marks && !(marks && first.is(Item::base));
    std::uint8_t id = 0, last_id = first.ligature_id;
    if (real) id = static_cast<std::uint8_t>(next_id_++ % 7 + 1);
    int last_count = first.component_count(), so_far = last_count;
    auto on = [&](const Item &mark) { return static_cast<std::uint8_t>(std::min(so_far - last_count + std::min(mark.component ? mark.component : last_count, last_count), 255)); };
    if (real) {
        first.ligature_id = id;
        first.component = 0;
        first.components = static_cast<std::uint8_t>(std::min(m.components, 15));
        if (first.kind == Kind::nonspacing_mark) first.kind = Kind::letter;
    }
    set_glyph(first, glyph, Item::ligated, real ? Item::ligature : 0);
    std::size_t at = at_ + 1, erased = 0;
    for (int i = 1; i < m.count; i++) {
        for (; at < m.at[i] - erased; at++)
            if (real) {
                items_[at].component = on(items_[at]);
                items_[at].ligature_id = id;
            }
        const Item &part = items_[at];
        last_id = part.ligature_id;
        last_count = part.is(Item::multiplied) && part.component ? 0 : part.component_count();
        so_far += last_count;
        items_.erase(at);
        erased++;
    }
    if (!of_marks && last_id)
        for (std::size_t i = at; i < items_.size() && items_[i].ligature_id == last_id && items_[i].component; i++) {
            items_[i].component = on(items_[i]);
            items_[i].ligature_id = id;
        }
    at_ = at;
}

bool Applier::replace_reverse(Bytes t, int place) {
    int before = t.u16(4);
    Bytes after = t.from(6 + 2 * index(before));
    Bytes glyphs = after.from(2 + 2 * index(after.u16(0)));
    if (place >= glyphs.u16(0)) return false;
    std::size_t at = at_;
    for (int i = 0; i < before; i++)
        if (at = next(at, -1, flags_, true, [&](const Item &item) { return covered(t.follow(6 + 2 * index(i)), item.glyph) >= 0 ? 1 : 0; }); at == none) return false;
    at = at_;
    for (int i = 0; i < after.u16(0); i++)
        if (at = next(at, 1, flags_, true, [&](const Item &item) { return covered(t.follow(8 + 2 * index(before) + 2 * index(i)), item.glyph) >= 0 ? 1 : 0; }); at == none) return false;
    set_glyph(items_[at_], glyphs.u16(2 + 2 * index(place)), 0);
    return true;
}

// ---- contexts ----

// Lookups to apply if glyphs match, between others. In formats 1, 2 and 3 of the tables,
// they are given as glyphs, classes and coverages.
struct Applier::Rule {
    Bytes table;   // that offsets start from
    int format = 0;
    Bytes before, input, after, records;                     // lists of 16-bit numbers
    int before_count = 0, input_count = 0, after_count = 0, record_count = 0;
    Bytes before_classes, input_classes, after_classes;
    bool skips_first = true; // the input begins with the second glyph

    Rule(Bytes table, int format) : table(table), format(format) {}
    // Reads the lists from r, where chained rules have three and others one.
    void read(Bytes r, bool chained) {
        std::size_t at = 0;
        auto list = [&](Bytes &items, int &count, int without) {
            count = r.u16(at);
            items = r.from(at + 2);
            at += 2 + 2 * index(std::max(count - without, 0));
        };
        skips_first = format != 3;
        if (chained) {
            list(before, before_count, 0);
            list(input, input_count, skips_first);
            list(after, after_count, 0);
            record_count = r.u16(at);
            records = r.from(at + 2);
        } else {
            input_count = r.u16(0);
            record_count = r.u16(2);
            input = r.from(4);
            records = r.from(4 + 2 * index(std::max(input_count - skips_first, 0)));
        }
    }
    bool fits(int glyph, Bytes list, int i, Bytes classes) const {
        std::size_t at = 2 * index(i);
        if (format == 1) return glyph == list.u16(at);
        if (format == 2) return class_of(classes, glyph) == list.u16(at);
        return covered(table.follow(static_cast<std::size_t>(list.data - table.data) + at), glyph) >= 0;
    }
    bool fits_input(int glyph, int i) const { return input && fits(glyph, input, i - skips_first, input_classes); }
};

// Calls visit(rule) for the rules about this glyph until it returns true.
// The glyphs around the one that rules are about, where these are certain. Some fonts have
// hundreds of rules for a glyph, and nearly all are ruled out by these two.
struct Neighbors {
    static constexpr int unknown = -2, none = -1;
    int before = unknown, after = unknown;
};

template <class Rule, class Visit> static bool each_rule(Bytes t, int glyph, bool chained, Neighbors around, Visit visit) {
    int format = t.u16(0);
    Rule rule(t, format);
    if (format == 3) {
        rule.read(t.from(2), chained);
        return rule.input_count && rule.fits_input(glyph, 0) && visit(rule);
    }
    int place = covered(t.follow(2), glyph);
    if (place < 0 || (format != 1 && format != 2)) return false;
    std::size_t sets = 4;
    if (format == 2) {
        rule.before_classes = t.follow(4);
        rule.input_classes = t.follow(chained ? 6 : 4);
        rule.after_classes = t.follow(8);
        place = class_of(rule.input_classes, glyph);
        sets = chained ? 10 : 6;
    }
    auto value = [&](Bytes classes, int neighbor) { return format == 2 && neighbor >= 0 ? class_of(classes, neighbor) : neighbor; }; // as in the rules
    const int before = value(rule.before_classes, around.before), input = value(rule.input_classes, around.after), after = value(rule.after_classes, around.after);
    auto ruled_out = [](int there, int wanted) { return there != Neighbors::unknown && there != wanted; };
    Bytes set = place < t.u16(sets) ? t.follow(sets + 2 + 2 * index(place)) : Bytes{};
    for (int i = 0, n = set.u16(0); i < n; i++) {
        Bytes r = set.follow(2 + 2 * index(i));
        if (!r) continue;
        std::size_t at = 0;
        if (chained) {
            int count = r.u16(0);
            if (count && ruled_out(before, r.u16(2))) continue;
            at = 2 + 2 * index(count);
        }
        int count = r.u16(at);
        if (count > 1 && ruled_out(input, r.u16(at + (chained ? 2 : 4)))) continue;
        if (chained && count == 1 && r.u16(at + 2) && ruled_out(after, r.u16(at + 4))) continue;
        rule.read(r, chained);
        if (visit(rule)) return true;
    }
    return false;
}

bool Applier::apply_context(Bytes t, int, bool chained) {
    Neighbors around;
    auto look = [&](int step) {
        for (std::size_t i = at_ + static_cast<std::size_t>(step); i < items_.size(); i += static_cast<std::size_t>(step))
            if (!ignores(items_[i], flags_)) return items_[i].invisible & Item::ignorable ? +Neighbors::unknown : items_[i].glyph;
        return +Neighbors::none;
    };
    if (t.u16(0) != 3) around = {look(-1), look(1)};
    return each_rule<Rule>(t, items_[at_].glyph, chained, around, [&](const Rule &rule) { return budget_-- > 0 && apply_rule(rule); });
}

bool Applier::apply_rule(const Rule &rule) {
    Matched m;
    if (!match(rule.input_count, [&](const Item &item, int i) { return rule.fits_input(item.glyph, i); }, m)) return false;
    std::size_t at = at_;
    for (int i = 0; i < rule.before_count; i++)
        if (at = next(at, -1, flags_, true, [&](const Item &item) { return rule.before && rule.fits(item.glyph, rule.before, i, rule.before_classes) ? 1 : 0; }); at == none) return false;
    at = m.end - 1;
    for (int i = 0; i < rule.after_count; i++)
        if (at = next(at, 1, flags_, true, [&](const Item &item) { return rule.after && rule.fits(item.glyph, rule.after, i, rule.after_classes) ? 1 : 0; }); at == none) return false;
    apply_records(m, rule.records, rule.record_count);
    return true;
}

// Applies other lookups at some of the matched places, which can move the places after them.
void Applier::apply_records(Matched &m, Bytes records, int count) {
    for (int i = 0; i < count && budget_ > 0; i++) {
        int which = records.u16(4 * index(i));
        if (which >= m.count || m.at[which] >= items_.size()) continue;
        std::size_t size = items_.size();
        at_ = m.at[which];
        if (!apply_nested(records.u16(2 + 4 * index(i)))) continue;
        long change = static_cast<long>(items_.size()) - static_cast<long>(size);
        if (!change) continue;
        long end = static_cast<long>(m.end) + change, here = static_cast<long>(m.at[which]);
        if (end < here) { change += here - end; end = here; }
        m.end = static_cast<std::size_t>(end);
        int next = which + 1; // the first place after the change
        if (change > 0) {
            if (change + m.count > longest) break;
        } else {
            change = std::max(change, static_cast<long>(next - m.count));
            next -= static_cast<int>(change);
        }
        int by = static_cast<int>(change);
        std::memmove(m.at + next + by, m.at + next, index(m.count - next) * sizeof m.at[0]);
        next += by;
        m.count += by;
        for (int k = which + 1; k < next; k++) m.at[k] = m.at[k - 1] + 1; // new glyphs
        for (; next < m.count; next++) m.at[next] += static_cast<std::size_t>(change);
    }
    at_ = std::min(m.end, items_.size());
}

bool Applier::would_replace(const Layout &layout, int number, const int *glyphs, int count, bool alone) {
    const Lookup &lookup = layout.substitution.lookups[index(number)];
    for (const Table &t : lookup.tables) {
        if (!t.glyphs.has(glyphs[0])) continue;
        if (t.type == 5 || t.type == 6) {
            if (each_rule<Rule>(t.data, glyphs[0], t.type == 6, {}, [&](const Rule &r) {
                    bool same = r.input_count == count && !(alone && (r.before_count || r.after_count));
                    for (int i = 1; same && i < count; i++) same = r.fits_input(glyphs[i], i);
                    return same;
                })) return true;
            continue;
        }
        int place = covered(t.data.follow(2), glyphs[0]);
        if (place < 0) continue;
        if (t.type != 4) {
            if (count == 1) return true;
            continue;
        }
        Bytes set = place < t.data.u16(4) ? t.data.follow(6 + 2 * index(place)) : Bytes{};
        for (int i = 0, n = set.u16(0); i < n; i++) {
            Bytes ligature = set.follow(2 + 2 * index(i));
            bool same = ligature.u16(2) == count;
            for (int k = 1; same && k < count; k++) same = ligature.u16(2 + 2 * index(k)) == glyphs[k];
            if (same) return true;
        }
    }
    return false;
}

// ---- GPOS ----

static std::size_t size_of(int format) { // of an adjustment: 2 bytes for each bit
    std::size_t n = 0;
    for (format &= 0xff; format; format &= format - 1) n += 2;
    return n;
}

// Offsets in the values are from the start of the part that they are in.
void Applier::adjust(Item &item, Bytes values, int format, Bytes parent) {
    std::size_t at = 0, change = size_of(format & 15);
    auto value = [&](int bit) {
        int v = 0;
        if (format & bit) v = values.i16(at), at += 2;
        if (format & bit << 4) v += layout_.change(parent, values.u16(change)), change += 2;
        return v;
    };
    item.x += value(1);
    item.y += value(2);
    item.advance += value(4);
}

bool Applier::move(const Table &t) {
    if (t.type == 7 || t.type == 8) return apply_context(t.data, 0, t.type == 8);
    int place = covered(t.data.follow(2), items_[at_].glyph);
    if (place < 0) return false;
    switch (t.type) {
    case 1: {
        int format = t.data.u16(4);
        if (t.data.u16(0) != 1 && place >= t.data.u16(6)) return false;
        adjust(items_[at_++], t.data.from(t.data.u16(0) == 1 ? 6 : 8 + index(place) * size_of(format)), format, t.data);
        return true;
    }
    case 2: return move_pair(t.data, place);
    case 3: return attach_cursive(t.data, place);
    case 4: case 5: case 6: return attach_mark(t.data, place, t.type);
    default: return false;
    }
}

bool Applier::move_pair(Bytes t, int place) {
    std::size_t second = next(at_, 1, flags_, false, [](const Item &) { return 2; });
    if (second == none) return false;
    int format1 = t.u16(4), format2 = t.u16(6), right = items_[second].glyph;
    std::size_t size1 = size_of(format1), size = size1 + size_of(format2);
    Bytes values, parent = t;
    if (t.u16(0) == 1) { // pairs of glyphs
        Bytes set = place < t.u16(8) ? t.follow(10 + 2 * index(place)) : Bytes{};
        int i = search(set.u16(0), static_cast<std::uint32_t>(right), [&](int k) { return set.number(2 + index(k) * (2 + size), 2); });
        if (i < 0) return false;
        values = set.from(4 + index(i) * (2 + size));
        parent = set;
    } else { // pairs of classes of glyphs
        int a = class_of(t.follow(8), items_[at_].glyph), b = class_of(t.follow(10), right);
        if (a >= t.u16(12) || b >= t.u16(14)) return false;
        values = t.from(16 + (index(a) * index(t.u16(14)) + index(b)) * size);
    }
    adjust(items_[at_], values, format1, parent);
    adjust(items_[second], values.from(size1), format2, parent);
    at_ = second + (format2 ? 1 : 0);
    return true;
}

// Anchors: x, y, and in the third format how they vary.
int Applier::x_of(Bytes anchor) const { return anchor.i16(2) + (anchor.u16(0) == 3 ? layout_.change(anchor, anchor.u16(6)) : 0); }
int Applier::y_of(Bytes anchor) const { return anchor.i16(4) + (anchor.u16(0) == 3 ? layout_.change(anchor, anchor.u16(8)) : 0); }

// Joins the end of one letter to the start of the next, which can be higher or lower.
bool Applier::attach_cursive(Bytes t, int place) {
    if (place >= t.u16(4)) return false;
    Bytes entry = t.follow(6 + 4 * index(place));
    std::size_t before = next(at_, -1, flags_, false, [](const Item &) { return 2; });
    if (!entry || before == none) return false;
    int place_before = covered(t.follow(2), items_[before].glyph);
    Bytes exit = place_before >= 0 && place_before < t.u16(4) ? t.follow(8 + 4 * index(place_before)) : Bytes{};
    if (!exit) return false;
    Item &a = items_[before], &b = items_[at_];
    if (left_) {
        int d = x_of(exit) + a.x;
        a.advance -= d;
        a.x -= d;
        b.advance = x_of(entry) + b.x;
    } else {
        a.advance = x_of(exit) + a.x;
        int d = x_of(entry) + b.x;
        b.advance -= d;
        b.x -= d;
    }
    // One of them stays on the line, and the other one follows it.
    std::size_t child = before, parent = at_;
    int y = y_of(entry) - y_of(exit);
    if (!(flags_ & 1)) { std::swap(child, parent); y = -y; }
    // If the child already follows another one, that one now follows the child, and so on.
    int link = 0, offset = 0;
    for (std::size_t i = child; i < items_.size() && i != parent && budget_-- > 0; i += static_cast<std::size_t>(link)) {
        Item &item = items_[i];
        int next = item.cursive ? item.attached : 0, y_before = item.y;
        item.attached = -link;
        if (link) {
            item.y = -offset;
            item.cursive = true;
        }
        if (!next) break;
        link = next;
        offset = y_before;
    }
    Item &c = items_[child], &p = items_[parent];
    c.attached = static_cast<int>(static_cast<long>(parent) - static_cast<long>(child));
    c.cursive = true;
    c.y = y;
    if (p.attached == -c.attached) { p.attached = 0; p.y = 0; }
    at_++;
    return true;
}

// Puts a mark to the anchor for its class on the letter, ligature or mark before it.
bool Applier::attach_mark(Bytes t, int place, int type) {
    Item &mark = items_[at_];
    Bytes places = t.follow(4), marks = t.follow(8), anchors = t.follow(10);
    int classes = t.u16(6), on = -1;
    std::size_t to = none;
    if (type == 6) {
        to = next(at_, -1, flags_ & ~(Item::base | Item::ligature | Item::mark), false, [](const Item &) { return 2; });
        if (to == none || !items_[to].is(Item::mark)) return false;
        // Both marks must be on the same thing, or one of them be a ligature.
        const Item &other = items_[to];
        bool same = mark.ligature_id == other.ligature_id && (!mark.ligature_id || mark.component == other.component);
        bool one = mark.ligature_id != other.ligature_id && ((mark.ligature_id && !mark.component) || (other.ligature_id && !other.component));
        if (!same && !one) return false;
        on = covered(places, other.glyph);
    } else {
        // Of glyphs that were one, the mark belongs to the first.
        auto part = [&](std::size_t i) {
            const Item &item = items_[i];
            if (!item.is(Item::multiplied) || !item.component) return false;
            if (type == 5) return true;
            if (!i) return false;
            const Item &before = items_[i - 1];
            return !before.is(Item::mark) && before.is(Item::multiplied) && before.ligature_id == item.ligature_id && item.component == before.component + 1;
        };
        for (to = at_;;) {
            to = next(to, -1, Item::mark, false, [](const Item &) { return 2; });
            if (to == none) return false;
            on = covered(places, items_[to].glyph);
            if (on >= 0 || !part(to)) break;
        }
    }
    if (on < 0 || place >= marks.u16(0) || on >= anchors.u16(0)) return false;
    Bytes matrix = anchors;
    int row = on;
    if (type == 5) { // a row for each component
        matrix = anchors.follow(2 + 2 * index(on));
        int rows = matrix.u16(0);
        if (!rows) return false;
        const Item &l = items_[to];
        row = l.ligature_id && l.ligature_id == mark.ligature_id && mark.component ? std::min(rows, static_cast<int>(mark.component)) - 1 : rows - 1;
    }
    int kind = marks.u16(2 + 4 * index(place));
    Bytes from = marks.follow(4 + 4 * index(place));
    Bytes anchor = kind < classes ? matrix.follow(2 + 2 * (index(row) * index(classes) + index(kind))) : Bytes{};
    if (!anchor) return false;
    mark.x = x_of(anchor) - x_of(from);
    mark.y = y_of(anchor) - y_of(from);
    // Letters that go up and down along a word take their marks with them.
    for (std::size_t i = to; budget_-- > 0;) {
        const Item &item = items_[i];
        mark.y += item.y;
        if (!item.attached || !item.cursive) break;
        i += static_cast<std::size_t>(item.attached);
        if (i >= items_.size()) break;
    }
    mark.attached = static_cast<int>(static_cast<long>(to) - static_cast<long>(at_));
    mark.cursive = false;
    at_++;
    return true;
}

void Applier::finish_positions() {
    std::vector<Item> &items = items_.close();
    // How far the lines go up to each item: marks are drawn after the glyph they are on.
    std::vector<long> before(items.size() + 1);
    for (std::size_t i = 0; i < items.size(); i++) before[i + 1] = before[i] + items[i].advance;
    std::vector<std::pair<std::size_t, std::size_t>> chain;
    for (std::size_t start = 0; start < items.size(); start++) {
        for (std::size_t i = start; items[i].attached;) {
            std::size_t to = i + static_cast<std::size_t>(items[i].attached);
            items[i].attached = 0;
            if (to >= items.size()) break;
            chain.push_back({i, to});
            i = to;
        }
        while (!chain.empty()) { // first what others are attached to
            auto [i, to] = chain.back();
            chain.pop_back();
            Item &item = items[i];
            if (item.cursive) { item.y += items[to].y; continue; }
            long x = left_ ? before[i + 1] - before[to + 1] : before[to] - before[i];
            item.x += items[to].x + static_cast<int>(x);
        }
    }
}

} // namespace gesso::font

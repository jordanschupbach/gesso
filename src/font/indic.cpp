// The syllables of Indian scripts. Their parts are written in the order of speech, but drawn
// in another one: some vowels go to the left of the consonants, and an r at the start becomes
// a mark at the end. The rules are those of the OpenType specification for these scripts, with
// the details as in HarfBuzz, which fonts are made for.
#include "shape.h"
#include <algorithm>

namespace gesso::font {

namespace {

constexpr std::uint32_t broken = 1, whole = 2, other = 0; // kinds of syllables, in the low bits

// Finds where a syllable ends. Each function returns the place after what it is about, or
// where it began if that is not there.
class Reader {
public:
    explicit Reader(const std::vector<Item> &items) : items_(items) {}

    // The longest syllable from here on, and its kind.
    std::size_t syllable(std::size_t at, std::uint32_t &kind) const {
        std::size_t end = at + 1;
        kind = other;
        auto longer = [&](std::size_t e, std::uint32_t k) { if (e > end || (e == end && kind == other && k != other)) { end = e; kind = k; } };
        std::size_t p = at + (is(at, Role::repha) || is(at, Role::with_stacker));
        if (consonant(p)) longer(tail(after_consonant(p)), whole);
        std::size_t r = reph(at);
        for (std::size_t v : {at, r}) {
            if (is(v, Role::vowel)) {
                std::size_t n = marks(v + 1);
                longer(std::max(tail(n), n + is(n, Role::joiner)), whole);
            }
            if (is(v, Role::dotted_circle)) longer(tail(marks(v + 1)), whole);
        }
        if (is(p, Role::placeholder)) longer(tail(marks(p + 1)), whole);
        if (is(at, Role::symbol)) longer(modifiers(at + 1 + is(at + 1, Role::nukta)), other);
        std::size_t b = std::max(tail(marks(at)), tail(marks(r)));
        if (b > at + is(at, Role::modifier_alone)) longer(b, broken);
        return end;
    }

private:
    bool is(std::size_t i, Role r) const { return i < items_.size() && items_[i].role == r; }
    bool consonant(std::size_t i) const { return is(i, Role::consonant) || is(i, Role::ra); }
    bool joiner(std::size_t i) const { return is(i, Role::joiner) || is(i, Role::non_joiner); }
    bool modifier(std::size_t i) const { return is(i, Role::modifier) || is(i, Role::modifier_alone); }

    std::size_t reph(std::size_t at) const {
        if (is(at, Role::ra) && is(at + 1, Role::virama)) return at + 2;
        return at + is(at, Role::repha);
    }
    std::size_t marks(std::size_t at) const { // that change a consonant
        std::size_t p = at + is(at, Role::non_joiner);
        if (is(p, Role::register_shifter)) at = p + 1;
        if (is(at, Role::nukta)) at += 1 + is(at + 1, Role::nukta);
        return at;
    }
    std::size_t after_consonant(std::size_t at) const {
        at++;
        return marks(at + is(at, Role::joiner));
    }
    std::size_t virama(std::size_t at) const {
        std::size_t p = at + joiner(at);
        if (!is(p, Role::virama)) return at;
        p++;
        if (is(p, Role::joiner)) p += 1 + is(p + 1, Role::nukta);
        return p;
    }
    std::size_t matra(std::size_t at) const {
        std::size_t p = at;
        while (joiner(p)) p++;
        if (is(p, Role::matra)) p++;
        else {
            p += modifier(p);
            if (!is(p, Role::matra_after)) return at;
            p++;
        }
        p += is(p, Role::nukta);
        return p + is(p, Role::virama);
    }
    std::size_t modifiers(std::size_t at) const {
        std::size_t p = at + joiner(at);
        if (modifier(p)) {
            p++;
            p += modifier(p);
            at = p + is(p, Role::non_joiner);
        }
        while (is(at, Role::accent)) at++;
        return at;
    }
    std::size_t tail(std::size_t at) const { // everything after the first consonant
        for (std::size_t v; (v = virama(at)) != at && consonant(v);) at = after_consonant(v);
        at += is(at, Role::medial);
        std::size_t end = modifiers(at);
        if (std::size_t v = virama(at); v != at) end = std::max(end, modifiers(v));
        if (is(at, Role::virama) && is(at + 1, Role::non_joiner)) end = std::max(end, modifiers(at + 2));
        for (std::size_t m; (m = matra(at)) != at;) end = std::max(end, modifiers(at = m));
        return end;
    }

    const std::vector<Item> &items_;
};

// Calls visit(from, to) for each syllable.
template <class Visit> void each_syllable(const std::vector<Item> &items, Visit visit) {
    for (std::size_t from = 0, to; from < items.size(); from = to) {
        for (to = from + 1; to < items.size() && items[to].syllable == items[from].syllable;) to++;
        visit(from, to);
    }
}

// What became part of a ligature no longer has its role.
template <class... Roles> bool is_one(const Item &item, Roles... roles) { return !item.is(Item::ligated) && ((item.role == roles) || ...); }
bool is_consonant(const Item &i) { return is_one(i, Role::consonant, Role::with_stacker, Role::ra, Role::medial, Role::vowel, Role::placeholder, Role::dotted_circle); }
bool is_joiner(const Item &i) { return is_one(i, Role::joiner, Role::non_joiner); }
bool is_virama(const Item &i) { return is_one(i, Role::virama); }
bool is_matra(const Item &i) { return i.role == Role::matra || i.role == Role::matra_after; }

void move_item(std::vector<Item> &items, std::size_t from, std::size_t to) {
    auto at = [&](std::size_t i) { return items.begin() + static_cast<std::ptrdiff_t>(i); };
    if (from < to) std::rotate(at(from), at(from + 1), at(to + 1));
    else std::rotate(at(to), at(from), at(from + 1));
}

bool would(const Layout &layout, const std::vector<int> &lookups, const int *glyphs, int count, bool alone) {
    for (int l : lookups) if (Applier::would_replace(layout, l, glyphs, count, alone)) return true;
    return false;
}

// Where the font puts a consonant that follows the base: below it, after it, or nowhere special.
Slot slot_of(const Layout &layout, const Plan &p, int consonant) {
    const int glyphs[] = {p.virama, consonant, p.virama}; // both orders are in use
    auto has = [&](const std::vector<int> &lookups) { return would(layout, lookups, glyphs, 2, p.alone) || would(layout, lookups, glyphs + 1, 2, p.alone); };
    if (has(p.below_lookups) || has(p.vattu_lookups)) return Slot::below;
    if (has(p.after_lookups) || has(p.before_base_lookups)) return Slot::after;
    return Slot::base;
}

void reorder_first(const Layout &layout, const Plan &p, std::vector<Item> &items, std::size_t start, std::size_t end) {
    if (p.script == tag("Knda") && start + 3 <= end && is_one(items[start], Role::ra) && is_virama(items[start + 1]) && is_one(items[start + 2], Role::joiner))
        std::swap(items[start + 1], items[start + 2]);

    // An r at the start can become the reph, a mark on what follows. Where that is unusual, it
    // only does with a joiner.
    std::size_t limit = start, base = end;
    bool has_reph = false, asks = p.script == tag("Telu");
    if (p.reph && p.script != tag("Mlym") && start + 3 <= end && (asks ? items[start + 2].role == Role::joiner : !is_joiner(items[start + 2]))) {
        const int glyphs[] = {items[start].glyph, items[start + 1].glyph, items[start + 2].glyph};
        has_reph = would(layout, p.reph_lookups, glyphs, 2, p.alone) || (asks && would(layout, p.reph_lookups, glyphs, 3, p.alone));
        if (has_reph) limit += 2;
    } else if (p.script == tag("Mlym") && items[start].role == Role::repha) {
        has_reph = true;
        limit++;
    }
    if (has_reph) {
        while (limit < end && is_joiner(items[limit])) limit++;
        base = start;
    }
    // The base is the last consonant that is not drawn below or after another one.
    bool below = false;
    for (std::size_t i = end; i-- > limit;) {
        if (is_consonant(items[i])) {
            base = i;
            if (items[i].slot != Slot::below && (items[i].slot != Slot::after || below)) break;
            below |= items[i].slot == Slot::below;
        } else if (i > start && items[i].role == Role::joiner && items[i - 1].role == Role::virama) break; // this asks for a half form
    }
    if (has_reph && base == start && limit - base <= 2) has_reph = false; // there is nothing else

    for (std::size_t i = start; i < base; i++) items[i].slot = std::min(Slot::before, items[i].slot);
    if (base < end) items[base].slot = Slot::base;
    if (has_reph) items[start].slot = Slot::reph;

    if (p.old_rules) // these want the first virama after the base behind the last consonant
        for (std::size_t i = base + 1; i < end; i++) {
            if (items[i].role != Role::virama) continue;
            std::size_t j = end - 1;
            while (j > i && !is_consonant(items[j]) && !(p.script == tag("Knda") && items[j].role == Role::virama)) j--;
            if (j > i && items[j].role != Role::virama) move_item(items, i, j);
            break;
        }

    // Small marks move with what they are on.
    Slot last = Slot::start;
    for (std::size_t i = start; i < end; i++) {
        Item &item = items[i];
        switch (item.role) {
        case Role::joiner: case Role::non_joiner: case Role::nukta: case Role::register_shifter: case Role::medial: case Role::virama:
            item.slot = last;
            if (item.role == Role::virama && last == Slot::before_matra) // it stays when a vowel moves to the left
                for (std::size_t j = i; j-- > start;)
                    if (items[j].slot != Slot::before_matra) { item.slot = items[j].slot; break; }
            break;
        default:
            if (item.slot == Slot::modifier) break;
            if (item.role == Role::matra_after && i > start && items[i - 1].role == Role::modifier) items[i - 1].slot = item.slot;
            last = item.slot;
        }
    }
    // Consonants after the base own what is between them and the one before.
    std::size_t before = base;
    for (std::size_t i = base + 1; i < end; i++) {
        if (is_consonant(items[i])) {
            for (std::size_t j = before + 1; j < i; j++) if (items[j].slot < Slot::modifier) items[j].slot = items[i].slot;
            before = i;
        } else if (is_matra(items[i])) before = i;
    }

    auto at = [&](std::size_t i) { return items.begin() + static_cast<std::ptrdiff_t>(i); };
    std::stable_sort(at(start), at(end), [](const Item &a, const Item &b) { return a.slot < b.slot; });
    // Of several vowels on the left, the last one is the leftmost, with its marks after it.
    std::size_t first_left = end, last_left = end;
    for (base = start; base < end && items[base].slot != Slot::base; base++)
        if (items[base].slot == Slot::before_matra) {
            if (first_left == end) first_left = base;
            last_left = base;
        }
    if (first_left < last_left) {
        std::reverse(at(first_left), at(last_left + 1));
        for (std::size_t i = first_left, j = i; j <= last_left; j++)
            if (is_matra(items[j])) { std::reverse(at(i), at(j + 1)); i = j + 1; }
    }

    // Which features the glyphs take depends on where they are now.
    for (std::size_t i = start; i < end && items[i].slot == Slot::reph; i++) items[i].features |= p.reph;
    bool only_after = p.script == tag("Telu") || p.script == tag("Knda");
    for (std::size_t i = start; i < base; i++) items[i].features |= p.half | (!p.old_rules && !only_after ? p.below : 0);
    for (std::size_t i = base + 1; i < end; i++) items[i].features |= p.below | p.above | p.after;
    if (p.old_rules && p.script == tag("Deva"))
        for (std::size_t i = start; i + 1 < base; i++) // an r can be below half forms too
            if (items[i].role == Role::ra && items[i + 1].role == Role::virama && (i + 2 == base || items[i + 2].role != Role::joiner)) {
                items[i].features |= p.below;
                items[i + 1].features |= p.below;
            }
    if (p.before_base && base + 2 < end)
        for (std::size_t i = base + 1; i + 1 < end; i++) { // an r that goes to the left
            const int glyphs[] = {items[i].glyph, items[i + 1].glyph};
            if (!would(layout, p.before_base_lookups, glyphs, 2, p.alone)) continue;
            items[i].features |= p.before_base;
            items[i + 1].features |= p.before_base;
            break;
        }
    for (std::size_t i = start + 1; i < end; i++) // a non-joiner prevents half forms before it
        if (is_one(items[i], Role::non_joiner))
            for (std::size_t j = i; j-- > start;) {
                items[j].features &= ~p.half;
                if (is_consonant(items[j])) break;
            }
}

void reorder_last(const Plan &p, std::vector<Item> &items, std::size_t start, std::size_t end) {
    for (std::size_t i = start; i < end; i++)
        if (p.virama && items[i].glyph == p.virama && items[i].is(Item::ligated) && items[i].is(Item::multiplied)) { // it was put back
            items[i].role = Role::virama;
            items[i].props &= static_cast<std::uint16_t>(~(Item::ligated | Item::multiplied));
        }

    bool try_before = p.before_base, no_halves = p.script == tag("Mlym") || p.script == tag("Taml");
    std::size_t base = start;
    while (base < end && items[base].slot < Slot::base) base++;
    if (base < end) {
        if (try_before)
            for (std::size_t i = base + 1; i < end; i++) {
                if (!(items[i].features & p.before_base)) continue;
                if (!(items[i].is(Item::replaced) && items[i].is_ligature_only())) { // it could have gone to the left, but did not
                    base = i;
                    while (base < end && is_virama(items[base])) base++;
                    if (base < end) items[base].slot = Slot::base;
                    try_before = false;
                }
                break;
            }
        if (base < end && p.script == tag("Mlym"))
            for (std::size_t i = base + 1; i < end; i++) { // past consonants that the font did not put below
                while (i < end && is_joiner(items[i])) i++;
                if (i == end || !is_virama(items[i])) break;
                i++;
                while (i < end && is_joiner(items[i])) i++;
                if (i < end && is_consonant(items[i]) && items[i].slot == Slot::below) {
                    base = i;
                    items[base].slot = Slot::base;
                }
            }
        if (base < end && start < base && items[base].slot > Slot::base) base--;
    }
    if (base == end && start < base && is_one(items[base - 1], Role::joiner)) base--;
    if (base < end) while (start < base && is_one(items[base], Role::nukta, Role::virama)) base--;

    // A vowel on the left goes as near to the base as consonants that did not become half
    // forms allow: right after their virama.
    if (start + 1 < end && start < base) {
        std::size_t to = base == end ? base - 2 : base - 1;
        if (!no_halves)
            for (;; to--) {
                while (to > start && !is_one(items[to], Role::matra, Role::matra_after, Role::virama)) to--;
                if (!is_virama(items[to]) || items[to].slot == Slot::before_matra) { to = start; break; }
                if (to + 1 >= end || items[to + 1].role != Role::joiner || to == start) break;
            }
        if (start < to && items[to].slot != Slot::before_matra)
            for (std::size_t i = to; i > start; i--)
                if (items[i - 1].slot == Slot::before_matra) {
                    if (i - 1 < base && base <= to) base--;
                    move_item(items, i - 1, to);
                    to--;
                }
    }

    // The reph goes to its place, unless the font already did something else with it.
    if (start + 1 < end && items[start].slot == Slot::reph && (items[start].role == Role::repha) != items[start].is_ligature_only()) {
        std::size_t to = start + 1;
        while (to < base && !is_virama(items[to])) to++;
        if (to < base) { // after the first virama that is still there
            if (to + 1 < base && is_joiner(items[to + 1])) to++;
        } else {
            to = end;
            if (p.reph_place == Plan::Reph::after_main) {
                to = base;
                while (to + 1 < end && items[to + 1].slot <= Slot::after_main) to++;
            } else if (p.reph_place == Plan::Reph::after_below) {
                to = base;
                while (to + 1 < end && items[to + 1].slot != Slot::after && items[to + 1].slot != Slot::last && items[to + 1].slot != Slot::modifier) to++;
            }
            if (to >= end) { // at the end, but before the modifiers
                to = end - 1;
                while (to > start && items[to].slot == Slot::modifier) to--;
                if (is_virama(items[to]))
                    for (std::size_t i = base + 1; i < to; i++) if (is_matra(items[i])) to--;
            }
        }
        move_item(items, start, to);
        if (start < base && base <= to) base--;
    }

    // An r that goes to the left does so like the vowels.
    if (try_before)
        for (std::size_t i = base + 1; i < end; i++) {
            if (!(items[i].features & p.before_base)) continue;
            if (items[i].is_ligature_only()) {
                std::size_t to = base;
                if (!no_halves) while (to > start && !is_one(items[to - 1], Role::matra, Role::matra_after, Role::virama)) to--;
                if (to > start && is_virama(items[to - 1]) && to < end && is_joiner(items[to])) to++;
                move_item(items, i, to);
            }
            break;
        }

    if (items[start].slot == Slot::before_matra) { // some have another form at the start of a word
        Kind before = start ? items[start - 1].kind : Kind::other;
        if (before != Kind::letter && before != Kind::format && before < Kind::spacing_mark) items[start].features |= p.word_start;
    }
}

} // namespace

void find_syllables(Items &all) {
    std::vector<Item> &items = all.close();
    Reader reader(items);
    std::uint32_t number = 1;
    for (std::size_t from = 0, to, i; from < items.size(); from = to) {
        std::uint32_t kind;
        to = reader.syllable(from, kind);
        for (i = from; i < to; i++) items[i].syllable = number << 2 | kind;
        number++;
    }
}

void insert_circles(const Plan &plan, Items &all, int circle) {
    auto is_reph = [&](const Item &i) { return plan.way == Plan::Way::universal ? i.part == Part::R : i.role == Role::repha; };
    std::uint32_t last = 0;
    for (std::size_t i = 0; i < all.size(); i++) {
        Item item = all[i];
        if ((item.syllable & 3) != broken || item.syllable == last) continue;
        last = item.syllable;
        while (i < all.size() && all[i].syllable == last && is_reph(all[i])) i++;
        Item c;
        c.glyph = circle;
        c.character = 0x25cc;
        c.cluster = item.cluster;
        c.features = item.features;
        c.syllable = last;
        c.role = Role::dotted_circle;
        c.part = Part::B;
        c.slot = Slot::end;
        all.insert(i, c);
    }
    all.close();
}

void reorder_first(const Layout &layout, const Plan &plan, Items &all) {
    std::vector<Item> &items = all.close();
    if (plan.virama)
        for (Item &item : items) if (item.slot == Slot::base) item.slot = slot_of(layout, plan, item.glyph);
    each_syllable(items, [&](std::size_t from, std::size_t to) {
        if ((items[from].syllable & 3) != other) reorder_first(layout, plan, items, from, to);
    });
}

void reorder_last(const Plan &plan, Items &all) {
    std::vector<Item> &items = all.close();
    each_syllable(items, [&](std::size_t from, std::size_t to) {
        reorder_last(plan, items, from, to);
        all.merge(from, to);
    });
}

} // namespace gesso::font

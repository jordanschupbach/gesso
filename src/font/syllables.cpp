#include "syllables.h"
#include <algorithm>
#include <bitset>
#include <initializer_list>

namespace gesso::font {

namespace {

// ---- grammars ----

struct Name { const char *name; int value; };
struct Rule { const char *name, *meaning; };

// Finds the longest text that one of several rules allows, and which one: the first of them if
// several do. Rules are made of kinds of characters and other rules, with | ? * + and brackets.
// They become a table with what each character leads to.
class Grammar {
public:
    // The names of the kinds, which are below 64; the rules; and which of them to look for.
    Grammar(std::initializer_list<Name> kinds, std::initializer_list<Rule> rules, std::initializer_list<const char *> wanted) : kinds_(kinds), rules_(rules) {
        int start = add();
        std::vector<int> ends;
        for (const char *name : wanted) {
            Piece p = read_name(name);
            nodes_[index(start)].free.push_back(p.from);
            ends.push_back(p.to);
        }
        // From nodes to states, which are sets of nodes that a text can lead to. Only those count
        // that wait for a character, and the ends.
        std::vector<int> waiting;
        for (int e : ends) nodes_[index(e)].number = static_cast<int>(waiting.size()), waiting.push_back(e);
        for (std::size_t i = 0; i < nodes_.size(); i++)
            if (nodes_[i].kind >= 0) nodes_[i].number = static_cast<int>(waiting.size()), waiting.push_back(static_cast<int>(i));
        auto from = [&](int node) {
            Set set;
            std::vector<bool> seen(nodes_.size());
            spread(node, set, seen);
            return set;
        };
        std::vector<Set> reach; // after the character that each waits for
        for (int i : waiting) reach.push_back(nodes_[index(i)].kind < 0 ? Set{} : from(nodes_[index(i)].next));
        std::vector<Set> states = {from(start)};
        for (std::size_t s = 0; s < states.size(); s++) {
            State state;
            std::vector<Set> next(64);
            for (std::size_t i = waiting.size(); i--;) {
                if (!states[s][i]) continue;
                if (i < ends.size()) state.rule = static_cast<int>(i);
                else next[index(nodes_[index(waiting[i])].kind)] |= reach[i];
            }
            for (std::size_t kind = 0; kind < 64; kind++) {
                if (next[kind].none()) continue;
                std::size_t to = static_cast<std::size_t>(std::find(states.begin(), states.end(), next[kind]) - states.begin());
                if (to == states.size()) states.push_back(next[kind]);
                state.next[kind] = static_cast<std::int16_t>(to);
            }
            states_.push_back(state);
        }
        nodes_ = {};
    }

    // The place after the longest match, and its rule; after one character with -1 if there is none.
    std::size_t match(const std::vector<std::uint8_t> &kinds, std::size_t from, int &rule) const {
        std::size_t end = from + 1;
        rule = -1;
        int state = 0;
        for (std::size_t i = from; i < kinds.size(); i++) {
            state = kinds[i] < 64 ? states_[index(state)].next[kinds[i]] : -1;
            if (state < 0) break;
            if (int r = states_[index(state)].rule; r >= 0) { rule = r; end = i + 1; }
        }
        return end;
    }

private:
    using Set = std::bitset<512>;
    struct Node { int kind = -1, next = -1, number = -1; std::vector<int> free; }; // free: also there without a character
    struct Piece { int from, to; };
    struct State {
        int rule = -1;
        std::int16_t next[64];
        State() { std::fill(std::begin(next), std::end(next), std::int16_t{-1}); }
    };

    static std::size_t index(int i) { return static_cast<std::size_t>(i); }
    int add() { nodes_.push_back({}); return static_cast<int>(nodes_.size()) - 1; }
    void join(int from, int to) { nodes_[index(from)].free.push_back(to); }
    void spread(int node, Set &set, std::vector<bool> &seen) const {
        if (seen[index(node)]) return;
        seen[index(node)] = true;
        const Node &n = nodes_[index(node)];
        if (n.number >= 0) set.set(index(n.number));
        for (int f : n.free) spread(f, set, seen);
    }

    Piece read_name(std::string_view name) {
        for (const Rule &r : rules_) if (name == r.name) { std::string_view s = r.meaning; return read(s); }
        Piece p = {add(), add()};
        for (const Name &k : kinds_) if (name == k.name) { nodes_[index(p.from)].kind = k.value; nodes_[index(p.from)].next = p.to; }
        return p;
    }
    Piece read(std::string_view &s) { // up to the end or a closing bracket
        Piece all = {add(), add()}, one = {-1, -1};
        auto finish = [&] { join(all.from, one.from); join(one.to, all.to); one = {-1, -1}; };
        while (!s.empty() && s[0] != ')') {
            char c = s[0];
            if (c == ' ') { s.remove_prefix(1); continue; }
            if (c == '|') { finish(); s.remove_prefix(1); continue; }
            Piece p;
            if (c == '(') {
                s.remove_prefix(1);
                p = read(s);
                s.remove_prefix(1);
            } else {
                std::size_t n = std::min(s.find_first_of(" |?*+()"), s.size());
                p = read_name(s.substr(0, n));
                s.remove_prefix(n);
            }
            if (!s.empty() && (s[0] == '?' || s[0] == '*' || s[0] == '+')) {
                Piece outer = {add(), add()};
                join(outer.from, p.from);
                join(p.to, outer.to);
                if (s[0] != '+') join(outer.from, outer.to);
                if (s[0] != '?') join(p.to, p.from);
                p = outer;
                s.remove_prefix(1);
            }
            if (one.from < 0) one = p;
            else { join(one.to, p.from); one.to = p.to; }
        }
        finish();
        return all;
    }

    std::vector<Name> kinds_;
    std::vector<Rule> rules_;
    std::vector<Node> nodes_;
    std::vector<State> states_;
};

constexpr int of(Role r) { return static_cast<int>(r); }
constexpr int of(Part p) { return static_cast<int>(p); }

// These three are as in HarfBuzz, which follows what fonts are made for.
const Grammar &khmer() {
    static const Grammar grammar(
        {{"C", of(Role::consonant)}, {"V", of(Role::vowel)}, {"Ra", of(Role::ra)}, {"H", of(Role::virama)}, {"ZWNJ", of(Role::non_joiner)}, {"ZWJ", of(Role::joiner)},
         {"Digit", of(Role::placeholder)}, {"Circle", of(Role::dotted_circle)}, {"Above", of(Role::vowel_above)}, {"Below", of(Role::vowel_below)}, {"Left", of(Role::vowel_left)},
         {"Right", of(Role::vowel_right)}, {"Robat", of(Role::robat)}, {"Sign", of(Role::khmer_sign)}, {"Last", of(Role::khmer_last)}},
        {{"letter", "C | Ra | V"},
         {"joiner", "ZWJ | ZWNJ"},
         {"consonant", "letter (joiner? Robat)?"},
         {"signs", "(joiner* Sign)*"},
         {"vowels", "Left? signs Below? signs (joiner? Above)? signs Right?"},
         {"tail", "signs vowels signs (H letter)? Last*"},
         {"broken", "Robat? (H consonant)* (H | tail)"},
         {"whole", "(consonant | Digit | Circle) broken"}},
        {"whole", "broken"});
    return grammar;
}

const Grammar &burmese() {
    static const Grammar grammar(
        {{"C", of(Role::consonant)}, {"IV", of(Role::vowel)}, {"DB", of(Role::nukta)}, {"H", of(Role::virama)}, {"ZWNJ", of(Role::non_joiner)}, {"ZWJ", of(Role::joiner)},
         {"SM", of(Role::modifier)}, {"SMPst", of(Role::modifier_alone)}, {"GB", of(Role::placeholder)}, {"Circle", of(Role::dotted_circle)}, {"A", of(Role::accent)},
         {"Ra", of(Role::ra)}, {"CS", of(Role::with_stacker)}, {"VAbv", of(Role::vowel_above)}, {"VBlw", of(Role::vowel_below)}, {"VPre", of(Role::vowel_left)},
         {"VPst", of(Role::vowel_right)}, {"As", of(Role::asat)}, {"MH", of(Role::medial_ha)}, {"MR", of(Role::medial_ra)}, {"MW", of(Role::medial_wa)},
         {"MY", of(Role::medial_ya)}, {"ML", of(Role::medial_la)}, {"PT", of(Role::tone)}, {"VS", of(Role::variation)}},
        {{"j", "ZWJ | ZWNJ"},
         {"k", "Ra As H"},
         {"sm", "SM | SMPst"},
         {"c", "C | Ra"},
         {"medials", "MY? As? MR? ((MW MH? ML? | MH ML? | ML) As?)?"},
         {"main_vowels", "(VPre VS?)* VAbv* VBlw* A* (DB As?)?"},
         {"vowels_after", "VPst MH? ML? As* VAbv* A* (DB As?)?"},
         {"tones", "sm | PT A* DB? As?"},
         {"complex_tail", "As* medials main_vowels vowels_after* tones* j?"},
         {"tail", "(H (c | IV) VS?)* (H | complex_tail)"},
         {"whole", "(k | CS)? (c | IV | GB | Circle) VS? tail"},
         {"alone", "j | SMPst"},
         {"broken", "k? VS? tail"}},
        {"whole", "alone", "broken"});
    return grammar;
}

const Grammar &universal() {
    using enum Part;
    static const Grammar grammar(
        {{"O", of(O)}, {"B", of(B)}, {"N", of(N)}, {"GB", of(GB)}, {"SUB", of(SUB)}, {"H", of(H)}, {"HN", of(HN)}, {"ZWNJ", of(ZWNJ)}, {"R", of(R)}, {"CS", of(CS)},
         {"IS", of(IS)}, {"Sk", of(Sk)}, {"G", of(G)}, {"J", of(J)}, {"SB", of(SB)}, {"SE", of(SE)}, {"HVM", of(HVM)}, {"HM", of(HM)}, {"HR", of(HR)}, {"RK", of(RK)},
         {"FAbv", of(FAbv)}, {"FBlw", of(FBlw)}, {"FPst", of(FPst)}, {"MAbv", of(MAbv)}, {"MBlw", of(MBlw)}, {"MPst", of(MPst)}, {"MPre", of(MPre)}, {"CMAbv", of(CMAbv)},
         {"CMBlw", of(CMBlw)}, {"VAbv", of(VAbv)}, {"VBlw", of(VBlw)}, {"VPst", of(VPst)}, {"VPre", of(VPre)}, {"VMAbv", of(VMAbv)}, {"VMBlw", of(VMBlw)}, {"VMPst", of(VMPst)},
         {"VMPre", of(VMPre)}, {"SMAbv", of(SMAbv)}, {"SMBlw", of(SMBlw)}, {"FMAbv", of(FMAbv)}, {"FMBlw", of(FMBlw)}, {"FMPst", of(FMPst)}},
        {{"h", "H | HVM | IS | Sk"},
         {"consonant_modifiers", "CMAbv* CMBlw* ((h B | SUB) CMAbv* CMBlw*)*"},
         {"medial_consonants", "MPre? MAbv? MBlw? MPst?"},
         {"dependent_vowels", "VPre* VAbv* VBlw* VPst* | H"},
         {"vowel_modifiers", "HVM? VMPre* VMAbv* VMBlw* VMPst*"},
         {"final_consonants", "FAbv* FBlw* FPst*"},
         {"final_modifiers", "FMAbv* FMBlw* | FMPst?"},
         {"start", "(R | CS)? (B | GB)"},
         {"middle", "consonant_modifiers medial_consonants dependent_vowels vowel_modifiers (Sk B)*"},
         {"complex_tail", "middle final_consonants final_modifiers"},
         {"number_joiner_tail", "(HN N)* HN"},
         {"number_tail", "(HN N)+"},
         {"symbol_tail", "SMAbv+ SMBlw* | SMBlw+"},
         {"virama_tail", "consonant_modifiers (IS | RK)"},
         {"sakot_tail", "middle Sk"},
         {"tail", "complex_tail | sakot_tail | symbol_tail | virama_tail"},
         {"whole", "start (virama_tail | sakot_tail | complex_tail) ZWNJ?"},
         {"number", "N (number_joiner_tail | number_tail?) ZWNJ?"},
         {"symbol", "(O | GB | SB) tail? ZWNJ?"},
         {"picture", "SB* G HR? HM? SE* (J SB* (G HR? HM? SE*)?)* ZWNJ?"},
         {"broken", "R? (tail | number_joiner_tail | number_tail) ZWNJ?"}},
        {"whole", "number", "symbol", "picture", "FMPst", "broken"});
    return grammar;
}

// ---- syllables ----

// Calls visit(from, to) for each syllable.
template <class Visit> void each_syllable(const std::vector<Item> &items, Visit visit) {
    for (std::size_t from = 0, to; from < items.size(); from = to) {
        for (to = from + 1; to < items.size() && items[to].syllable == items[from].syllable;) to++;
        visit(from, to);
    }
}

std::uint32_t kind_of(const Item &item) { return item.syllable & syllable::kinds; }
bool is_reordered(const Item &item) { return kind_of(item) == syllable::whole || kind_of(item) == syllable::broken; }

// The items move, those between make room, and all get one cluster.
void move_item(Items &all, std::size_t from, std::size_t to) {
    if (from == to) return;
    all.merge(std::min(from, to), std::max(from, to) + 1);
    std::vector<Item> &items = all.close();
    auto at = [&](std::size_t i) { return items.begin() + static_cast<std::ptrdiff_t>(i); };
    if (from < to) std::rotate(at(from), at(from + 1), at(to + 1));
    else std::rotate(at(to), at(from), at(from + 1));
}

// Finds syllables by the roles of the characters; kinds are those of the rules.
void find(Items &all, const Grammar &grammar, std::initializer_list<std::uint32_t> kinds) {
    std::vector<Item> &items = all.close();
    std::vector<std::uint8_t> roles;
    roles.reserve(items.size());
    for (const Item &item : items) roles.push_back(static_cast<std::uint8_t>(item.role));
    std::uint32_t number = 1;
    for (std::size_t from = 0, to; from < items.size(); from = to, number++) {
        int rule;
        to = grammar.match(roles, from, rule);
        std::uint32_t kind = rule < 0 ? syllable::other : *(kinds.begin() + rule);
        for (std::size_t i = from; i < to; i++) items[i].syllable = number << 2 | kind;
    }
}

} // namespace

// ---- Khmer ----

void reorder_khmer(const Plan &p, Items &all, int circle) {
    find(all, khmer(), {syllable::whole, syllable::broken});
    if (circle) insert_circles(p, all, circle);
    std::vector<Item> &items = all.close();
    each_syllable(items, [&](std::size_t start, std::size_t end) {
        if (!is_reordered(items[start])) return;
        for (std::size_t i = start + 1; i < end; i++) items[i].features |= p.below | p.above | p.after;
        int below = 0; // letters under the first one
        for (std::size_t i = start + 1; i < end; i++) {
            if (items[i].role == Role::virama && below <= 2 && i + 1 < end) {
                below++;
                if (items[i + 1].role != Role::ra) continue;
                // This one goes to the left, with the sign before it.
                items[i].features |= p.before_base;
                items[i + 1].features |= p.before_base;
                move_item(all, i, start);
                move_item(all, i + 1, start + 1);
                for (std::size_t k = i + 2; k < end; k++) items[k].features |= p.after_ro;
                below = 2;
            } else if (items[i].role == Role::vowel_left) move_item(all, i, start);
        }
    });
}

// ---- Burmese ----

void find_burmese(Items &all) { find(all, burmese(), {syllable::whole, syllable::other, syllable::broken}); }

void reorder_burmese(const Plan &plan, Items &all, int circle) {
    if (circle) insert_circles(plan, all, circle);
    std::vector<Item> &items = all.close();
    auto at = [&](std::size_t i) { return items.begin() + static_cast<std::ptrdiff_t>(i); };
    auto is_letter = [](const Item &i) {
        return !i.is(Item::ligated) && (i.role == Role::consonant || i.role == Role::with_stacker || i.role == Role::ra || i.role == Role::vowel ||
                                        i.role == Role::placeholder || i.role == Role::dotted_circle);
    };
    each_syllable(items, [&](std::size_t start, std::size_t end) {
        if (!is_reordered(items[start])) return;
        // Three characters at the start can stand for a small sign over the letter after them.
        bool has_reph = start + 3 <= end && items[start].role == Role::ra && items[start + 1].role == Role::asat && items[start + 2].role == Role::virama;
        std::size_t limit = has_reph ? start + 3 : start, base = start;
        for (std::size_t i = limit; i < end; i++) if (is_letter(items[i])) { base = i; break; }

        std::size_t i = start;
        for (; i < limit; i++) items[i].slot = Slot::after_main;
        for (; i < base; i++) items[i].slot = Slot::before;
        if (i < end) items[i++].slot = Slot::base;
        Slot slot = Slot::after_main;
        for (; i < end; i++) {
            Item &item = items[i];
            if (item.role == Role::medial_ra) item.slot = Slot::before;
            else if (item.role == Role::vowel_left) item.slot = Slot::before_matra;
            else if (item.role == Role::variation) item.slot = items[i - 1].slot;
            else if (slot == Slot::after_main && item.role == Role::vowel_below) item.slot = slot = Slot::below;
            else if (slot == Slot::below && item.role == Role::accent) item.slot = Slot::before_below;
            else if (slot == Slot::below && item.role != Role::vowel_below) item.slot = slot = Slot::after_below;
            else item.slot = slot;
        }
        if (!std::is_sorted(at(start), at(end), [](const Item &a, const Item &b) { return a.slot < b.slot; })) all.merge(start, end);
        std::stable_sort(at(start), at(end), [](const Item &a, const Item &b) { return a.slot < b.slot; });

        // Of several vowels on the left, the last one is the leftmost, with what belongs to it after it.
        std::size_t first = start;
        while (first < end && items[first].slot != Slot::before_matra) first++;
        std::size_t last = first;
        while (last < end && items[last].slot == Slot::before_matra) last++;
        if (last - first < 2) return;
        std::reverse(at(first), at(last));
        for (std::size_t from = first, k = first; k < last; k++)
            if (items[k].role == Role::vowel_left) { std::reverse(at(from), at(k + 1)); from = k + 1; }
    });
}

// ---- the rules for many scripts ----

void find_universal(const Plan &p, Items &all) {
    std::vector<Item> &items = all.close();
    // Some characters are not looked at: joiners, and non-joiners before marks.
    std::vector<std::uint8_t> parts;
    std::vector<std::size_t> where;
    for (std::size_t i = 0; i < items.size(); i++) {
        if (items[i].part == Part::CGJ) continue;
        if (items[i].part == Part::ZWNJ) {
            std::size_t next = i + 1;
            while (next < items.size() && items[next].part == Part::CGJ) next++;
            if (next < items.size() && items[next].kind >= Kind::spacing_mark) continue;
        }
        parts.push_back(static_cast<std::uint8_t>(items[i].part));
        where.push_back(i);
    }
    where.push_back(items.size());
    constexpr std::uint32_t kinds[] = {syllable::whole, syllable::number, syllable::whole, syllable::other, syllable::other, syllable::broken};
    std::uint32_t number = 1;
    for (std::size_t from = 0, to; from < parts.size(); from = to, number++) {
        int rule;
        to = universal().match(parts, from, rule);
        std::uint32_t kind = rule < 0 ? syllable::other : kinds[rule];
        for (std::size_t i = where[from]; i < where[to]; i++) items[i].syllable = number << 2 | kind;
    }

    // The font may have a sign for an r at the start, and in some scripts forms for the first,
    // middle and last syllables of a word.
    const std::uint32_t forms = p.isolated | p.initial | p.middle | p.final;
    bool joins = false; // the syllable before
    std::size_t before = 0;
    std::uint32_t form = 0;
    each_syllable(items, [&](std::size_t start, std::size_t end) {
        std::size_t limit = items[start].part == Part::R ? 1 : std::min<std::size_t>(3, end - start);
        for (std::size_t i = start; i < start + limit; i++) items[i].features |= p.reph;
        if (!forms || p.letters_join) return;
        auto give = [&](std::size_t from, std::size_t to, std::uint32_t f) { for (std::size_t i = from; i < to; i++) items[i].features = (items[i].features & ~forms) | f; };
        if (kind_of(items[start]) == syllable::other) joins = false;
        else {
            if (joins) give(before, start, form == p.final ? p.middle : p.initial);
            form = joins ? p.final : p.isolated;
            give(start, end, form);
            joins = true;
        }
        before = start;
    });
}

void forget_replaced(Items &all) {
    for (Item &item : all.close()) item.props &= static_cast<std::uint16_t>(~Item::replaced);
}

void found_reph(const Plan &p, Items &all) {
    std::vector<Item> &items = all.close();
    if (p.reph)
        each_syllable(items, [&](std::size_t start, std::size_t end) {
            for (std::size_t i = start; i < end && items[i].features & p.reph; i++)
                if (items[i].is(Item::replaced)) { items[i].part = Part::R; break; }
        });
    forget_replaced(all);
}

void found_before_base(Items &all) {
    std::vector<Item> &items = all.close();
    each_syllable(items, [&](std::size_t start, std::size_t end) {
        for (std::size_t i = start; i < end; i++)
            if (items[i].is(Item::replaced)) { items[i].part = Part::VPre; break; }
    });
}

void reorder_universal(const Plan &plan, Items &all, int circle) {
    if (circle) insert_circles(plan, all, circle);
    std::vector<Item> &items = all.close();
    auto is_halant = [](const Item &i) { return (i.part == Part::H || i.part == Part::HVM || i.part == Part::IS) && !i.is(Item::ligated); };
    auto is_after_base = [&](const Item &i) { return (i.part >= Part::first_after_base && i.part <= Part::last_after_base) || is_halant(i); };
    each_syllable(items, [&](std::size_t start, std::size_t end) {
        if (!is_reordered(items[start])) return;
        if (items[start].part == Part::R && end - start > 1) { // to the end, but before vowels and signs
            std::size_t to = start + 1;
            while (to < end && !is_after_base(items[to])) to++;
            move_item(all, start, to - 1);
        }
        std::size_t first = start; // what goes to the left goes here
        for (std::size_t i = start; i < end; i++) {
            if (is_halant(items[i])) first = i + 1;
            else if ((items[i].part == Part::VPre || items[i].part == Part::VMPre) && (items[i].is(Item::ligated) || !items[i].component) && first < i) move_item(all, i, first);
        }
    });
}

// ---- Thai and Lao ----

namespace {

// Old Thai fonts have marks for other places as characters for private use: those of Windows,
// and others of the Macintosh.
struct ThaiForm { char32_t character, windows, macintosh; };
constexpr ThaiForm lower[] = {{0xe48, 0xf70a, 0xf88b}, {0xe49, 0xf70b, 0xf88e}, {0xe4a, 0xf70c, 0xf891}, {0xe4b, 0xf70d, 0xf894}, {0xe4c, 0xf70e, 0xf897},
                              {0xe38, 0xf718, 0xf89b}, {0xe39, 0xf719, 0xf89c}, {0xe3a, 0xf71a, 0xf89d}};
constexpr ThaiForm lower_left[] = {{0xe48, 0xf705, 0xf88c}, {0xe49, 0xf706, 0xf88f}, {0xe4a, 0xf707, 0xf892}, {0xe4b, 0xf708, 0xf895}, {0xe4c, 0xf709, 0xf898}};
constexpr ThaiForm further_left[] = {{0xe48, 0xf713, 0xf88a}, {0xe49, 0xf714, 0xf88d}, {0xe4a, 0xf715, 0xf890}, {0xe4b, 0xf716, 0xf893}, {0xe4c, 0xf717, 0xf896}, {0xe31, 0xf710, 0xf884},
                                     {0xe34, 0xf701, 0xf885}, {0xe35, 0xf702, 0xf886}, {0xe36, 0xf703, 0xf887}, {0xe37, 0xf704, 0xf888}, {0xe47, 0xf712, 0xf889}, {0xe4d, 0xf711, 0xf899}};
constexpr ThaiForm without_tail[] = {{0xe0d, 0xf70f, 0xf89a}, {0xe10, 0xf700, 0xf89e}};

void choose_thai_forms(const CharacterMap &characters, std::vector<Item> &items) {
    auto among = [](char32_t c, std::u32string_view set) { return set.find(c) != set.npos; };
    auto use = [&](Item &item, const auto &forms) {
        for (const ThaiForm &f : forms) {
            if (f.character != item.character) continue;
            for (char32_t c : {f.windows, f.macintosh}) if (characters.glyph(c)) { item.character = c; return; }
        }
    };
    // What there is above the letter: nothing, its own stroke, that and a mark, or enough;
    // and below it: nothing, a tail that can go, or something that stays.
    enum { nothing, stroke, stroke_and_mark, full } above = full;
    enum { free, tail, taken } below = taken;
    std::size_t letter = 0;
    for (std::size_t i = 0; i < items.size(); i++) {
        char32_t c = items[i].character;
        if (c == 0xe31 || (c >= 0xe34 && c <= 0xe37) || c == 0xe47 || c == 0xe4d || c == 0xe4e) { // a vowel above
            if (above == stroke) use(items[i], further_left);
            above = above == stroke ? stroke_and_mark : full;
        } else if (c >= 0xe38 && c <= 0xe3a) { // one below
            if (below == tail) use(items[letter], without_tail);
            else if (below == taken) use(items[i], lower);
            below = taken;
        } else if (c >= 0xe48 && c <= 0xe4c) { // a tone
            if (above == nothing) use(items[i], lower);
            else if (above == stroke) use(items[i], lower_left);
            else if (above == stroke_and_mark) use(items[i], further_left);
            above = above == stroke ? stroke_and_mark : full;
        } else {
            bool consonant = c >= 0xe01 && c <= 0xe2e;
            above = !consonant ? full : among(c, U"\u0e1b\u0e1d\u0e1f") ? stroke : nothing;
            below = !consonant || among(c, U"\u0e0e\u0e0f") ? taken : among(c, U"\u0e0d\u0e10") ? tail : free;
            letter = i;
        }
    }
}

} // namespace

void prepare_thai(const Plan &plan, const CharacterMap &characters, std::vector<Item> &items) {
    auto is_above = [](char32_t c) {
        c &= ~char32_t{0x80}; // Lao is like Thai, a bit further on
        return c == 0xe31 || c == 0xe3b || (c >= 0xe34 && c <= 0xe37) || (c >= 0xe47 && c <= 0xe4e);
    };
    for (std::size_t i = 0; i < items.size(); i++) {
        char32_t c = items[i].character;
        if (c != 0xe33 && c != 0xeb3) continue;
        std::size_t to = i;
        while (to && is_above(items[to - 1].character)) to--;
        Item ring = make_item(c - 0xe33 + 0xe4d, items[i ? i - 1 : 0].cluster, about(c - 0xe33 + 0xe4d));
        Item rest = make_item(c - 1, items[i].cluster, about(c - 1));
        ring.features = rest.features = items[i].features;
        items[i] = rest;
        items.insert(items.begin() + static_cast<std::ptrdiff_t>(to), ring);
        i++;
    }
    if (plan.old_thai) choose_thai_forms(characters, items);
}

} // namespace gesso::font

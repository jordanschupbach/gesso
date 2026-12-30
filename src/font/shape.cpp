#include "shape.h"
#include "bidi.h"
#include "syllables.h"
#include <algorithm>
#include <string>

namespace gesso::font {

// ---- which features there are, and in which order ----

namespace {

struct Feature {
    std::uint32_t tag;
    bool everywhere = true; // else only at glyphs that have its bit
    bool past_non_joiner = true, past_joiner = true, in_syllable = false;
    int stage = 0;
    std::uint32_t bit = 0;
};

constexpr std::uint32_t everywhere_bit = 1u << 31;

// Collects features. If one is added twice, it stays where it was first.
class Features {
public:
    void add(const char *name, Feature f = {0}) {
        f.tag = tag(name);
        f.stage = stage;
        for (Feature &old : all)
            if (old.tag == f.tag) { old.everywhere |= f.everywhere; return; }
        all.push_back(f);
    }
    void next_stage(Plan::Then then = Plan::Then::nothing) {
        after.push_back(then);
        stage++;
    }
    std::vector<Feature> all;
    std::vector<Plan::Then> after; // what follows each stage
    int stage = 0;
};

// Turns the features of a stage into steps, in the order of the lookups in the font.
std::vector<Step> steps_of(std::vector<Step> steps) {
    std::stable_sort(steps.begin(), steps.end(), [](const Step &a, const Step &b) { return a.lookup < b.lookup; });
    std::vector<Step> merged;
    for (const Step &s : steps) {
        if (merged.empty() || merged.back().lookup != s.lookup) { merged.push_back(s); continue; }
        merged.back().features |= s.features;
        merged.back().past_non_joiner &= s.past_non_joiner;
        merged.back().past_joiner &= s.past_joiner;
    }
    return merged;
}

struct IndicScript {
    const char *script, *old_tag, *new_tag;
    char32_t virama;
    Plan::Reph reph;
};
constexpr IndicScript indic_scripts[] = {
    {"Deva", "deva", "dev2", 0x94d, Plan::Reph::before_after}, {"Beng", "beng", "bng2", 0x9cd, Plan::Reph::after_below},
    {"Guru", "guru", "gur2", 0xa4d, Plan::Reph::before_below}, {"Gujr", "gujr", "gjr2", 0xacd, Plan::Reph::before_after},
    {"Orya", "orya", "ory2", 0xb4d, Plan::Reph::after_main},   {"Taml", "taml", "tml2", 0xbcd, Plan::Reph::after_last},
    {"Telu", "telu", "tel2", 0xc4d, Plan::Reph::after_last},   {"Knda", "knda", "knd2", 0xccd, Plan::Reph::after_last},
    {"Mlym", "mlym", "mlm2", 0xd4d, Plan::Reph::after_main}};

const IndicScript *indic(std::uint32_t script) {
    for (const IndicScript &s : indic_scripts) if (tag(s.script) == script) return &s;
    return nullptr;
}

// The names that fonts have for a script.
std::vector<std::uint32_t> script_tags(std::uint32_t script) {
    if (const IndicScript *s = indic(script)) return {(tag(s->new_tag) & ~0xffu) | '3', tag(s->new_tag), tag(s->old_tag)};
    if (script == tag("Hira")) return {tag("kana")};
    if (script == tag("Laoo")) return {tag("lao ")};
    if (script == tag("Yiii")) return {tag("yi  ")};
    if (script == tag("Nkoo")) return {tag("nko ")};
    if (script == tag("Vaii")) return {tag("vai ")};
    if (script == tag("Mymr")) return {tag("mym2"), tag("mymr")};
    return {script | 0x20000000}; // with a small letter
}

bool joins(std::uint32_t script) {
    for (const char *s : {"Arab", "Syrc", "Mong", "Nkoo", "Mand", "Adlm", "Rohg", "Phag", "Mani", "Phlp", "Sogd", "Chrs", "Ougr"}) if (tag(s) == script) return true;
    return false;
}

// Those with the rules of the "universal shaping engine".
bool is_universal(std::uint32_t script) {
    constexpr std::string_view all =
        "Tibt Mong Sinh Buhd Hano Tglg Tagb Limb Tale Bugi Khar Sylo Tfng Bali Nkoo Phag Cham Kali Lepc Rjng Saur Sund Egyp Java Kthi Mtei Lana Tavt Batk Brah Mand Cakm Plrd Shrd Takr "
        "Dupl Gran Khoj Sind Mahj Mani Modi Hmng Phlp Sidd Tirh Ahom Mult Adlm Bhks Marc Newa Gonm Soyo Zanb Dogr Gong Rohg Maka Medf Sogo Sogd Elym Nand Hmnp Wcho Chrs Diak Kits Yezi "
        "Cpmn Ougr Tnsa Toto Vith Kawi Nagm Gara Gukh Krai Onao Sunu Todr Tutg Berf Sidt Tayo Tols ";
    const char name[] = {static_cast<char>(script >> 24), static_cast<char>(script >> 16 & 127), static_cast<char>(script >> 8 & 127), static_cast<char>(script & 127), ' '};
    return all.find(std::string_view(name, 5)) != all.npos;
}

bool script_runs_left(std::uint32_t script) {
    for (const char *s : {"Arab", "Hebr", "Syrc", "Thaa", "Nkoo", "Samr", "Mand", "Adlm", "Rohg", "Yezi", "Cprt", "Khar", "Phnx", "Lydi", "Avst", "Armi", "Phli", "Prti", "Sarb", "Orkh",
                          "Hatr", "Hung", "Narb", "Nbat", "Palm", "Phlp", "Mani", "Merc", "Mero", "Elym", "Mend", "Sogo", "Sogd", "Chrs", "Ougr", "Gara", "Sidt"}) if (tag(s) == script) return true;
    return false;
}

} // namespace

std::unique_ptr<Plan> Shaper::make_plan(std::uint32_t script, bool left) const {
    auto plan = std::make_unique<Plan>();
    Plan &p = *plan;
    p.script = script;
    p.left = left;
    std::vector<std::uint32_t> tags = script_tags(script);
    std::uint32_t sub = layout_.substitution.choose_script(tags), pos = layout_.positioning.choose_script(tags);
    bool general = sub == tag("DFLT") || sub == tag("dflt") || sub == tag("latn") || !sub;
    const IndicScript *syllables = indic(script);
    if (syllables && (!general || !sub)) p.way = (sub & 0xff) == '3' ? Plan::Way::universal : Plan::Way::syllables;
    else if (script == tag("Khmr")) p.way = Plan::Way::khmer;
    else if (script == tag("Mymr")) p.way = (!general || !sub) && sub != tag("mymr") ? Plan::Way::burmese : Plan::Way::plain;
    else if (is_universal(script)) p.way = !general || !sub ? Plan::Way::universal : Plan::Way::plain;
    else if (joins(script) && (!general || script == tag("Arab"))) p.way = Plan::Way::joining;

    Features f;
    const Feature some = {0, false};
    f.add("rvrn");
    f.next_stage();
    if (left) { f.add("rtla"); f.add("rtlm", some); }
    else { f.add("ltra"); f.add("ltrm"); }
    if (p.way == Plan::Way::joining) {
        // Letters get their forms before they become ligatures. A joiner only joins, and
        // does not ask for a ligature.
        const Feature all = {0, true, true, false}, form = {0, false, true, false};
        f.next_stage();
        f.add("ccmp", all);
        f.add("locl", all);
        for (const char *t : {"isol", "fina", "fin2", "fin3", "medi", "med2", "init"}) {
            f.next_stage();
            f.add(t, form);
        }
        f.next_stage();
        f.add("rlig", all);
        if (script == tag("Arab")) f.next_stage();
        f.add("calt", all);
        std::vector<int> unused;
        if (!layout_.substitution.find(sub, tag("rclt"), unused)) f.next_stage();
        for (const char *t : {"liga", "clig", "mset"}) f.add(t, all);
    } else if (p.way == Plan::Way::syllables) {
        const Feature all = {0, true, false, false, true}, part = {0, false, false, false, true}, early = {0, true, true, true, true};
        f.next_stage(Plan::Then::find_syllables);
        f.add("locl", early);
        f.add("ccmp", early);
        f.next_stage(Plan::Then::reorder_first);
        for (const char *t : {"nukt", "akhn", "rphf", "rkrf", "pref", "blwf", "abvf", "half", "pstf", "vatu", "cjct"}) {
            std::string_view name = t;
            f.add(t, name == "nukt" || name == "akhn" || name == "rkrf" || name == "vatu" || name == "cjct" ? all : part);
            f.next_stage(name == "cjct" ? Plan::Then::reorder_last : Plan::Then::nothing);
        }
        f.add("init", part);
        for (const char *t : {"pres", "abvs", "blws", "psts", "haln"}) f.add(t, all);
    } else if (p.way == Plan::Way::khmer) {
        const Feature early = {0, true, true, true, true}, part = {0, false, false, false, true};
        f.next_stage(Plan::Then::reorder_khmer);
        for (const char *t : {"locl", "ccmp"}) f.add(t, early);
        for (const char *t : {"pref", "blwf", "abvf", "pstf", "cfar"}) f.add(t, part);
        f.next_stage();
        for (const char *t : {"pres", "abvs", "blws", "psts"}) f.add(t, {0, true, false, false});
    } else if (p.way == Plan::Way::burmese) {
        const Feature early = {0, true, true, true, true}, all = {0, true, true, false, true};
        f.next_stage(Plan::Then::find_burmese);
        for (const char *t : {"locl", "ccmp"}) f.add(t, early);
        f.next_stage(Plan::Then::reorder_burmese);
        for (const char *t : {"rphf", "pref", "blwf", "pstf"}) { f.add(t, all); f.next_stage(); }
        for (const char *t : {"pres", "abvs", "blws", "psts"}) f.add(t, {0, true, true, false});
    } else if (p.way == Plan::Way::universal) {
        const Feature early = {0, true, true, true, true}, all = {0, true, true, false, true};
        f.next_stage(Plan::Then::find_universal);
        for (const char *t : {"locl", "ccmp", "nukt"}) f.add(t, early);
        f.add("akhn", all);
        f.next_stage(Plan::Then::forget_replaced); // the next two stages ask what they did
        f.add("rphf", {0, false, true, false, true});
        f.next_stage(Plan::Then::found_reph);
        f.add("pref", all);
        f.next_stage(Plan::Then::found_before_base);
        for (const char *t : {"rkrf", "abvf", "blwf", "half", "pstf", "vatu", "cjct"}) f.add(t, all);
        f.next_stage(Plan::Then::reorder_universal);
        for (const char *t : {"isol", "init", "medi", "fina"}) f.add(t, some);
        f.next_stage();
        for (const char *t : {"abvs", "blws", "haln", "pres", "psts"}) f.add(t, {0, true, true, false});
    }
    const Feature marks = {0, true, false, false};
    for (const char *t : {"abvm", "blwm", "ccmp", "locl"}) f.add(t);
    for (const char *t : {"mark", "mkmk"}) f.add(t, marks);
    for (const char *t : {"rlig", "calt", "clig", "curs", "dist", "kern"}) f.add(t);
    if (p.way != Plan::Way::syllables && p.way != Plan::Way::khmer) f.add("liga");
    f.add("rclt");
    f.next_stage();

    std::uint32_t next_bit = 1;
    p.substitutions.resize(f.after.size());
    for (std::size_t i = 0; i < f.after.size(); i++) p.substitutions[i].then = f.after[i];
    auto add = [](std::vector<Step> &steps, const std::vector<int> &lookups, const Feature &feature) {
        for (int l : lookups) steps.push_back({l, feature.bit, feature.past_non_joiner, feature.past_joiner, feature.in_syllable});
    };
    std::vector<int> required;
    Feature always = {0};
    always.bit = everywhere_bit;
    if (layout_.substitution.find_required(sub, required)) add(p.substitutions[0].steps, required, always);
    required.clear();
    if (layout_.positioning.find_required(pos, required)) add(p.positions, required, always);
    bool has_kern = false;
    for (Feature &feature : f.all) {
        std::vector<int> subs, moves;
        bool in_sub = layout_.substitution.find(sub, feature.tag, subs), in_pos = layout_.positioning.find(pos, feature.tag, moves);
        if (!in_sub && !in_pos) continue;
        feature.bit = feature.everywhere ? everywhere_bit : next_bit;
        if (!feature.everywhere) next_bit <<= 1;
        add(p.substitutions[static_cast<std::size_t>(feature.stage)].steps, subs, feature);
        add(p.positions, moves, feature);
        if (feature.tag == tag("kern") && in_pos) has_kern = true;
    }
    for (Plan::Stage &s : p.substitutions) s.steps = steps_of(std::move(s.steps));
    p.positions = steps_of(std::move(p.positions));
    p.thai = script == tag("Thai") || script == tag("Laoo");
    p.old_thai = script == tag("Thai") && sub != tag("thai");
    p.kerning = !has_kern && !p.thai && (p.way == Plan::Way::plain || p.way == Plan::Way::joining);

    auto bit = [&](const char *name) {
        for (const Feature &feature : f.all) if (feature.tag == tag(name)) return feature.bit;
        return 0u;
    };
    p.mirrored = bit("rtlm");
    p.isolated = bit("isol"), p.final = bit("fina"), p.final2 = bit("fin2"), p.final3 = bit("fin3"), p.middle = bit("medi"), p.middle2 = bit("med2"), p.initial = bit("init");
    p.reph = bit("rphf"), p.before_base = bit("pref"), p.below = bit("blwf"), p.above = bit("abvf"), p.half = bit("half"), p.after = bit("pstf"), p.after_ro = bit("cfar");
    p.letters_join = p.way == Plan::Way::universal && joins(script);
    if (p.way == Plan::Way::syllables) {
        p.word_start = p.initial;
        p.reph_place = syllables->reph;
        p.old_rules = sub != tag(syllables->new_tag);
        p.alone = !p.old_rules && script != tag("Mlym");
        p.virama = characters_.glyph(syllables->virama);
        layout_.substitution.find(sub, tag("rphf"), p.reph_lookups);
        layout_.substitution.find(sub, tag("pref"), p.before_base_lookups);
        layout_.substitution.find(sub, tag("blwf"), p.below_lookups);
        layout_.substitution.find(sub, tag("pstf"), p.after_lookups);
        layout_.substitution.find(sub, tag("vatu"), p.vattu_lookups);
    }
    return plan;
}

const Plan &Shaper::plan(std::uint32_t script, bool left) const {
    std::lock_guard lock(mutex_);
    std::unique_ptr<Plan> &p = plans_[std::uint64_t{script} << 1 | left];
    if (!p) p = make_plan(script, left);
    return *p;
}

// ---- from characters to glyphs ----

Item make_item(char32_t c, std::uint32_t at, const Character &about) {
    Item item;
    item.character = c;
    item.cluster = at;
    item.kind = about.kind;
    item.combining = about.is_mark() ? about.combining : 0;
    item.role = about.role;
    item.slot = about.slot;
    item.part = about.part;
    item.features = everywhere_bit;
    if (is_ignorable(c)) {
        item.invisible = Item::ignorable;
        if (c == 0x200c) item.invisible |= Item::non_joiner;
        if (c == 0x200d) item.invisible |= Item::joiner;
        if (c == 0x34f || (c >= 0x180b && c <= 0x180f && c != 0x180e) || (c >= 0xe0020 && c <= 0xe007f)) item.invisible |= Item::hidden;
    }
    return item;
}

static bool may_split(char32_t c, const Plan &plan) {
    // These are letters of their own in the scripts of India.
    return plan.way != Plan::Way::syllables || (c != 0x931 && c != 0x9dc && c != 0x9dd && c != 0xb94);
}

// Adds a character as its parts, if the font has these. With least, no further than needed.
bool Shaper::take_apart(char32_t c, const Plan &plan, bool least, const Item &from, std::vector<Item> &out) const {
    char32_t a, b;
    // Some vowels of Khmer are written around the letter. Their left part is a vowel by itself.
    if (plan.way == Plan::Way::khmer && ((c >= 0x17be && c <= 0x17c0) || c == 0x17c4 || c == 0x17c5)) a = 0x17c1, b = c;
    else if (!may_split(c, plan) || !split(c, a, b)) return false;
    int second = b ? characters_.glyph(b) : 0, first = characters_.glyph(a);
    if (b && !second) return false;
    auto add = [&](char32_t part, int glyph) {
        Item item = make_item(part, from.cluster, about(part));
        item.glyph = glyph;
        out.push_back(item);
    };
    if ((least && first) || !take_apart(a, plan, least, from, out)) {
        if (!first) return false;
        add(a, first);
    }
    if (b) add(b, second);
    return true;
}

void Shaper::add_character(Item item, const Plan &plan, bool least, bool whole, std::vector<Item> &out) const {
    char32_t c = item.character;
    if (c == '\t') c = ' ';
    item.glyph = characters_.glyph(c);
    if (item.glyph && (least || whole)) { out.push_back(item); return; }
    if (take_apart(c, plan, least, item, out)) return;
    if (!item.glyph) {
        if (item.kind == Kind::space) item.glyph = characters_.glyph(' ');
        if (c == 0x2011) item.glyph = characters_.glyph(0x2010); // the hyphen that does not break
    }
    out.push_back(item);
}

// Which marks above and below come first, in Arabic: these are parts of letters.
static bool is_part_of_letter(char32_t c) {
    for (char32_t m : {0x654, 0x655, 0x658, 0x6dc, 0x6e3, 0x6e7, 0x6e8, 0x8ca, 0x8cb, 0x8cd, 0x8ce, 0x8cf, 0x8d3, 0x8f3}) if (m == c) return true;
    return false;
}

static void sort_marks(std::vector<Item> &items, std::size_t from, std::size_t to, const Plan &plan) {
    auto at = [&](std::size_t i) { return items.begin() + static_cast<std::ptrdiff_t>(i); };
    std::stable_sort(at(from), at(to), [](const Item &a, const Item &b) { return a.combining < b.combining; });
    if (plan.way == Plan::Way::joining) {
        std::size_t start = from, i = from;
        for (int kind : {220, 230}) { // below, above
            while (i < to && items[i].combining < kind) i++;
            std::size_t end = i;
            while (end < to && items[end].combining == kind && is_part_of_letter(items[end].character)) end++;
            for (std::size_t k = i; k < end; k++) items[k].combining = kind == 220 ? 25 : 26;
            std::rotate(at(start), at(i), at(end));
            start += end - i;
            i = end;
        }
    }
    if (plan.script == tag("Hebr"))
        for (std::size_t i = from + 2; i < to; i++) { // a meteg comes before some vowels
            int a = items[i - 2].combining, b = items[i - 1].combining, c = items[i].combining;
            if ((a == 20 || a == 21) && (b == 22 || b == 23) && (c == 25 || c == 220)) { std::swap(items[i - 1], items[i]); break; }
        }
}

// Accented letters can be one character or several, and one glyph or several. This takes what
// the font has, and brings marks into their usual order.
std::vector<Item> Shaper::find_glyphs(std::vector<Item> items, const Plan &plan) const {
    bool parts = plan.way != Plan::Way::plain && plan.way != Plan::Way::joining, any_marks = false, whole = false; // marks can go to different places
    std::vector<Item> out;
    out.reserve(items.size());
    for (std::size_t i = 0; i < items.size(); i++) {
        auto is_mark = [&](std::size_t k) { return k < items.size() && items[k].kind >= Kind::spacing_mark; };
        bool in_group = (i && is_mark(i)) || is_mark(i + 1);
        any_marks |= in_group;
        if (!in_group) whole = false;
        else if (!i || !is_mark(i)) {
            whole = false; // letters whose variant is chosen are not taken apart
            for (std::size_t k = i; k == i || is_mark(k); k++) whole |= (items[k].character >= 0xfe00 && items[k].character <= 0xfe0f) || (items[k].character >= 0xe0100 && items[k].character <= 0xe01ef);
        }
        add_character(items[i], plan, !parts && !in_group, whole, out);
    }
    if (!any_marks) return out;
    for (std::size_t i = 0; i < out.size(); i++) {
        if (!out[i].combining) continue;
        std::size_t end = i + 1;
        while (end < out.size() && out[end].combining) end++;
        if (end - i <= 32) sort_marks(out, i, end, plan);
        i = end;
    }
    for (std::size_t i = 1; i + 1 < out.size(); i++) // only this one's effect on the order was wanted
        if (out[i].character == 0x34f && (!out[i + 1].combining || out[i - 1].combining <= out[i + 1].combining)) out[i].invisible &= static_cast<std::uint8_t>(~Item::hidden);

    items.clear();
    std::size_t letter = 0;
    for (std::size_t i = 0; i < out.size(); i++) {
        const Item &mark = out[i];
        if (i && mark.kind >= Kind::spacing_mark && (letter + 1 == items.size() || items.back().combining < mark.combining)) {
            Item &before = items[letter];
            bool can = !parts || plan.way == Plan::Way::burmese || before.kind < Kind::spacing_mark;
            char32_t c = !can ? 0 : plan.way == Plan::Way::syllables && before.character == 0x9af && mark.character == 0x9bc ? 0x9df : joined(before.character, mark.character);
            if (int glyph = c ? characters_.glyph(c) : 0) {
                Item whole = make_item(c, before.cluster, about(c));
                whole.features = before.features;
                whole.glyph = glyph;
                before = whole;
                continue;
            }
        }
        items.push_back(mark);
        if (!mark.combining) letter = items.size() - 1;
    }
    return items;
}

// ---- letters that join ----

// Gives each letter the feature for its form, which depends on the letters around it.
static void find_forms(std::vector<Item> &items, const Plan &plan) {
    enum Form : std::uint8_t { none, isolated, final, final2, final3, middle, middle2, initial };
    const std::uint32_t features[] = {0, plan.isolated, plan.final, plan.final2, plan.final3, plan.middle, plan.middle2, plan.initial};
    // What follows from the letters so far, by how the last one joins: the form that it gets
    // now (none: it keeps its own), the form of this letter, and the next state.
    struct Rule { Form before, now; int next; };
    enum { closed, after_right, open, open_middle, after_alaph, after_alaph2, after_dalath };
    constexpr Rule rules[7][6] = {
        // none             left                  right                 both                  alaph (Syriac)         dalath and rish
        {{none, none, closed}, {none, isolated, open}, {none, isolated, after_right}, {none, isolated, open}, {none, isolated, after_right}, {none, isolated, after_dalath}},
        {{none, none, closed}, {none, isolated, open}, {none, isolated, after_right}, {none, isolated, open}, {none, final2, after_alaph2}, {none, isolated, after_dalath}},
        {{none, none, closed}, {none, isolated, open}, {initial, final, after_right}, {initial, final, open_middle}, {initial, final, after_alaph}, {initial, final, after_dalath}},
        {{none, none, closed}, {none, isolated, open}, {middle, final, after_right}, {middle, final, open_middle}, {middle, final, after_alaph}, {middle, final, after_dalath}},
        {{none, none, closed}, {none, isolated, open}, {middle2, isolated, after_right}, {middle2, isolated, open}, {middle2, final2, after_alaph2}, {middle2, isolated, after_dalath}},
        {{none, none, closed}, {none, isolated, open}, {isolated, isolated, after_right}, {isolated, isolated, open}, {isolated, final2, after_alaph2}, {isolated, isolated, after_dalath}},
        {{none, none, closed}, {none, isolated, open}, {none, isolated, after_right}, {none, isolated, open}, {none, final3, after_alaph2}, {none, isolated, after_dalath}}};
    std::vector<Form> forms(items.size(), none);
    int state = closed;
    std::size_t before = 0;
    for (std::size_t i = 0; i < items.size(); i++) {
        Joining j = about(items[i].character).joining;
        if (j == Joining::transparent) continue;
        const Rule &rule = rules[state][static_cast<int>(j)];
        if (rule.before) forms[before] = rule.before;
        forms[i] = rule.now;
        state = rule.next;
        before = i;
    }
    for (std::size_t i = 0; i < items.size(); i++) {
        char32_t c = items[i].character;
        if (i && ((c >= 0x180b && c <= 0x180d) || c == 0x180f)) forms[i] = forms[i - 1]; // these choose a variant of a Mongolian letter
        items[i].features |= features[forms[i]];
    }
}

// ---- a run ----

void Shaper::add_kerning(std::vector<Item> &items, bool left) const {
    Item *before = nullptr;
    for (Item &item : items) {
        if (item.is(Item::mark) || item.invisible & Item::ignorable) continue;
        if (before) {
            Item &a = left ? item : *before, &b = left ? *before : item;
            int k = kerning_.between(a.glyph, b.glyph), half = k >> 1;
            a.advance += half;
            b.advance += k - half;
            b.x += k - half;
        }
        before = &item;
    }
}

// Whether a character continues what a reader sees as one with the character before it.
static bool continues(const Shaper::Letter *letters, std::size_t i) {
    char32_t c = letters[i].character, before = letters[i - 1].character;
    if (letters[i].about.is_mark() || c == 0x200d || (c >= 0x1f3fb && c <= 0x1f3ff) || (c >= 0xe0020 && c <= 0xe007f) || (c >= 0xff9e && c <= 0xff9f)) return true;
    if (before == 0x200d) return (c >= 0x2190 && c != 0x25cc && c < 0x2c00) || (c >= 0x1f000 && c < 0x20000); // of pictures
    auto flag = [&](std::size_t k) { return letters[k].character >= 0x1f1e6 && letters[k].character <= 0x1f1ff; };
    std::size_t flags = 0;
    if (flag(i)) for (std::size_t k = i; k-- && flag(k) && flags < 1000;) flags++;
    return flags % 2;
}

void Shaper::shape(const Letter *letters, std::size_t count, std::uint32_t script, bool to_the_left, std::vector<Placed> &out) const {
    // Fonts expect the characters of a script in the order of reading. If they run the other
    // way, they are turned around first. Numbers in Arabic run to the right anyway.
    bool left = to_the_left, natural = script_runs_left(script);
    if (natural && !left) {
        bool letter = false, digit = false;
        for (std::size_t i = 0; i < count; i++) {
            letter |= letters[i].about.kind == Kind::letter;
            digit |= letters[i].about.kind == Kind::digit;
        }
        natural = letter || !digit;
    }
    const Plan &p = plan(script, natural);

    std::vector<Item> characters;
    characters.reserve(count);
    for (std::size_t i = 0; i < count; i++) {
        char32_t c = letters[i].character;
        Item item = make_item(c, letters[i].at, letters[i].about);
        if (i && continues(letters, i)) item.cluster = characters.back().cluster;
        if (to_the_left) {
            if (char32_t m = mirrored(c); m != c && characters_.glyph(m)) item.character = m;
            else item.features |= p.mirrored;
        }
        characters.push_back(item);
    }
    if (left != natural) { // marks stay after their letters
        left = natural;
        std::reverse(characters.begin(), characters.end());
        for (std::size_t from = 0, to; from < characters.size(); from = to) {
            for (to = from + 1; to < characters.size() && characters[to].cluster == characters[from].cluster;) to++;
            std::reverse(characters.begin() + static_cast<std::ptrdiff_t>(from), characters.begin() + static_cast<std::ptrdiff_t>(to));
        }
    }

    Items items;
    if (p.thai) prepare_thai(p, characters_, characters);
    items.close() = find_glyphs(std::move(characters), p);
    if (p.way == Plan::Way::joining || p.letters_join) find_forms(items.close(), p);
    for (Item &item : items.close())
        if (layout_.has_classes) item.props = layout_.props(item.glyph);
        else item.props = item.kind == Kind::nonspacing_mark && !(item.invisible & Item::ignorable) ? Item::mark : Item::base;

    Applier applier(layout_, items, left);
    GlyphSet present;
    auto update_present = [&] { for (const Item &item : items.close()) present.add(item.glyph, item.glyph); };
    update_present();
    const int circle = p.way >= Plan::Way::syllables ? characters_.glyph(0x25cc) : 0;
    for (const Plan::Stage &stage : p.substitutions) {
        for (const Step &step : stage.steps) {
            if (!layout_.substitution.lookups[static_cast<std::size_t>(step.lookup)].glyphs.meets(present)) continue;
            applier.substitute(step);
            update_present();
        }
        switch (stage.then) {
        case Plan::Then::nothing: break;
        case Plan::Then::find_syllables: find_syllables(items); break;
        case Plan::Then::reorder_first:
            if (circle) insert_circles(p, items, circle);
            reorder_first(layout_, p, items);
            break;
        case Plan::Then::reorder_last: reorder_last(p, items); break;
        case Plan::Then::reorder_khmer: reorder_khmer(p, items, circle); break;
        case Plan::Then::find_burmese: find_burmese(items); break;
        case Plan::Then::reorder_burmese: reorder_burmese(p, items, circle); break;
        case Plan::Then::find_universal: find_universal(p, items); break;
        case Plan::Then::forget_replaced: forget_replaced(items); break;
        case Plan::Then::found_reph: found_reph(p, items); break;
        case Plan::Then::found_before_base: found_before_base(items); break;
        case Plan::Then::reorder_universal: reorder_universal(p, items, circle); break;
        }
        if (stage.then != Plan::Then::nothing && circle) present.add(circle, circle);
    }

    std::vector<Item> &all = items.close();
    int space = characters_.glyph(' ');
    for (Item &item : all) {
        item.advance = metrics_.advance(item.glyph);
        char32_t c = item.character;
        if (item.kind == Kind::space && c >= 0x2000 && c <= 0x200a && item.glyph == space && !characters_.glyph(c)) { // spaces that the font does not have
            constexpr int part_of_em[] = {2, 1, 2, 1, 3, 4, 6, 0, 0, 5, 16};
            if (int part = part_of_em[c - 0x2000]) item.advance = (units_ + part / 2) / part;
            else item.advance = metrics_.advance(characters_.glyph(c == 0x2007 ? '0' : '.'));
        }
    }
    // Marks have no width, or lose it: in some scripts before they get their places, in some after.
    auto take_width = [&] {
        for (Item &item : items.close()) {
            if (!item.is(Item::mark)) continue;
            if (!layout_.has_positioning && !left) item.x -= item.advance; // back over the letter
            item.advance = 0;
        }
    };
    if (p.way == Plan::Way::burmese || p.way == Plan::Way::universal) take_width();
    for (const Step &step : p.positions)
        if (layout_.positioning.lookups[static_cast<std::size_t>(step.lookup)].glyphs.meets(present)) applier.position(step);
    std::vector<Item> &placed = items.close();
    if (p.kerning) add_kerning(placed, left);
    if (p.way == Plan::Way::plain || p.way == Plan::Way::joining) take_width();
    for (Item &item : placed) if (item.invisible & Item::ignorable && !item.is(Item::replaced)) item.advance = item.x = 0;
    applier.finish_positions();
    for (std::size_t i = 0; i < placed.size(); i++) {
        const Item &item = placed[left ? placed.size() - 1 - i : i];
        bool tab = item.character == '\t', visible = !tab && !(item.invisible & Item::ignorable && !item.is(Item::replaced));
        out.push_back({visible ? item.glyph : -1, item.x, item.y, tab ? 4 * item.advance : item.advance, item.cluster, to_the_left});
    }
}

// ---- a line ----

char32_t next_character(std::string_view text, std::size_t &at) {
    auto byte = [&](std::size_t i) { return i < text.size() ? static_cast<std::uint8_t>(text[i]) : 0u; };
    std::uint32_t first = byte(at++);
    if (first < 0x80) return first;
    if (first < 0xc2 || first > 0xf4) return 0xfffd;
    int more = first >= 0xf0 ? 3 : first >= 0xe0 ? 2 : 1;
    std::uint32_t c = first & (0x3fu >> more);
    // The second byte is limited: no longer forms than needed, no surrogates, nothing above U+10FFFF.
    std::uint32_t low = first == 0xe0 ? 0xa0 : first == 0xf0 ? 0x90 : 0x80, high = first == 0xed ? 0x9f : first == 0xf4 ? 0x8f : 0xbf;
    for (; more; more--, low = 0x80, high = 0xbf) {
        if (byte(at) < low || byte(at) > high) return 0xfffd;
        c = c << 6 | (byte(at++) & 0x3f);
    }
    return c;
}

Line::Line(std::string_view text, bool to_the_left) {
    letters.reserve(text.size());
    bool both_ways = to_the_left;
    for (std::size_t at = 0; at < text.size();) {
        std::uint32_t begin = static_cast<std::uint32_t>(at);
        char32_t c = next_character(text, at);
        if (c < 32 && c != '\t') continue; // control characters
        letters.push_back({c, begin, about(c)});
        Bidi b = letters.back().about.bidi;
        both_ways |= b == Bidi::R || b == Bidi::AL || b == Bidi::AN || (b >= Bidi::LRE && b <= Bidi::PDI);
    }
    std::vector<std::uint8_t> level(letters.size());
    if (both_ways) {
        std::u32string characters;
        for (const Shaper::Letter &l : letters) characters += l.character;
        level = levels(characters, to_the_left);
    }
    // Signs and marks belong to the script around them.
    std::uint32_t script = tag("Zyyy");
    auto is_common = [](std::uint32_t s) { return s == tag("Zyyy") || s == tag("Zinh"); };
    for (const Shaper::Letter &l : letters) if (!is_common(l.about.script)) { script = l.about.script; break; }
    for (std::size_t i = 0; i < letters.size(); i++) {
        std::uint32_t own = letters[i].about.script;
        if (!is_common(own)) script = own;
        if (runs.empty() || runs.back().script != script || runs.back().level != level[i]) runs.push_back({i, i, script, level[i]});
        runs.back().to = i + 1;
    }
}

bool Line::continues(std::size_t letter) const { return letter && font::continues(letters.data(), letter); }

bool joins_words(std::uint32_t script) { return joins(script) || indic(script) || is_universal(script) || script == tag("Khmr") || script == tag("Mymr"); }

} // namespace gesso::font

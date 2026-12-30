#include "bidi.h"
#include <algorithm>
#include <cstddef>
#include <numeric>

namespace gesso::font {

namespace {

using Classes = std::vector<Bidi>;
constexpr std::size_t none = static_cast<std::size_t>(-1);
constexpr int max_depth = 125;

bool opens_isolate(Bidi b) { return b == Bidi::LRI || b == Bidi::RLI || b == Bidi::FSI; }
// These only change levels, and are then ignored.
bool is_removed(Bidi b) { return b == Bidi::BN || (b >= Bidi::LRE && b <= Bidi::PDF); }
bool is_neutral(Bidi b) { return b == Bidi::B || b == Bidi::S || b == Bidi::WS || b == Bidi::ON || opens_isolate(b) || b == Bidi::PDI; }

// For each start of an isolated part its end, and the other way round.
std::vector<std::size_t> match_isolates(const Classes &classes) {
    std::vector<std::size_t> other(classes.size(), none), open;
    for (std::size_t i = 0; i < classes.size(); i++) {
        if (opens_isolate(classes[i])) open.push_back(i);
        if (classes[i] == Bidi::PDI && !open.empty()) {
            other[i] = open.back();
            other[open.back()] = i;
            open.pop_back();
        }
    }
    return other;
}

// The first letter in this part, without what is isolated in it: 1 if it runs to the left,
// 0 if to the right, -1 if there is none.
int first_letter(const Classes &classes, const std::vector<std::size_t> &other, std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; i++) {
        if (classes[i] == Bidi::L) return 0;
        if (classes[i] == Bidi::R || classes[i] == Bidi::AL) return 1;
        if (opens_isolate(classes[i])) {
            if (other[i] == none) return -1;
            i = other[i];
        }
    }
    return -1;
}

// Rules X1 to X8: levels from the characters that start and end parts. Where they force a
// direction, the classes change.
void find_levels(Classes &classes, const std::vector<std::size_t> &other, std::uint8_t base, std::vector<std::uint8_t> &levels) {
    struct Part { std::uint8_t level; Bidi forced; bool isolate; };
    std::vector<Part> parts = {{base, Bidi::ON, false}};
    int too_deep_isolates = 0, too_deep = 0, isolates = 0;
    for (std::size_t i = 0; i < classes.size(); i++) {
        Bidi c = classes[i];
        auto force = [&] { if (parts.back().forced != Bidi::ON) classes[i] = parts.back().forced; };
        auto begin = [&](bool left, Bidi forced, bool isolate) {
            int level = parts.back().level, next = left ? (level + 1) | 1 : (level + 2) & ~1;
            if (next <= max_depth && !too_deep_isolates && !too_deep) {
                isolates += isolate;
                parts.push_back({static_cast<std::uint8_t>(next), forced, isolate});
            } else if (isolate) too_deep_isolates++;
            else if (!too_deep_isolates) too_deep++;
        };
        levels[i] = parts.back().level;
        if (c == Bidi::RLE || c == Bidi::RLO) begin(true, c == Bidi::RLO ? Bidi::R : Bidi::ON, false);
        else if (c == Bidi::LRE || c == Bidi::LRO) begin(false, c == Bidi::LRO ? Bidi::L : Bidi::ON, false);
        else if (opens_isolate(c)) {
            force();
            begin(c == Bidi::RLI || (c == Bidi::FSI && first_letter(classes, other, i + 1, other[i] == none ? classes.size() : other[i]) == 1), Bidi::ON, true);
        } else if (c == Bidi::PDI) {
            if (too_deep_isolates) too_deep_isolates--;
            else if (isolates) {
                too_deep = 0;
                while (!parts.back().isolate) parts.pop_back();
                parts.pop_back();
                isolates--;
            }
            levels[i] = parts.back().level;
            force();
        } else if (c == Bidi::PDF) {
            if (too_deep_isolates) {}
            else if (too_deep) too_deep--;
            else if (!parts.back().isolate && parts.size() > 1) parts.pop_back();
        } else if (c == Bidi::B) levels[i] = base;
        else if (c != Bidi::BN) force();
    }
}

// Characters of one level that belong together, also across isolated parts between them.
// Outside, there is text that runs as before and after say.
struct Sequence {
    std::vector<std::size_t> places;
    std::uint8_t level;
    Bidi before, after;
};

std::vector<Sequence> find_sequences(const Classes &original, const std::vector<std::size_t> &other, const std::vector<std::uint8_t> &levels, std::uint8_t base) {
    std::vector<std::size_t> kept;
    for (std::size_t i = 0; i < original.size(); i++) if (!is_removed(original[i])) kept.push_back(i);
    std::vector<Sequence> sequences;
    std::vector<std::size_t> continues(original.size(), none); // at the start of an isolated part: its sequence
    auto direction = [](int level) { return level & 1 ? Bidi::R : Bidi::L; };
    for (std::size_t from = 0, to; from < kept.size(); from = to) {
        std::uint8_t level = levels[kept[from]];
        for (to = from + 1; to < kept.size() && levels[kept[to]] == level;) to++;
        std::size_t first = kept[from], last = kept[to - 1], s = none;
        if (original[first] == Bidi::PDI && other[first] != none) s = continues[other[first]];
        if (s == none) {
            s = sequences.size();
            sequences.push_back({{}, level, direction(std::max(level, from ? levels[kept[from - 1]] : base)), Bidi::ON});
        }
        sequences[s].places.insert(sequences[s].places.end(), kept.begin() + static_cast<std::ptrdiff_t>(from), kept.begin() + static_cast<std::ptrdiff_t>(to));
        bool open = opens_isolate(original[last]);
        sequences[s].after = direction(std::max(level, to < kept.size() && !(open && other[last] == none) ? levels[kept[to]] : base));
        if (open) continues[last] = s;
    }
    return sequences;
}

// Rules W1 to W7: numbers, and signs and marks at them.
void resolve_numbers(const Sequence &s, Classes &c) {
    std::size_t n = c.size();
    Bidi before = s.before;
    for (std::size_t i = 0; i < n; i++) { // marks are as what they are on
        if (c[i] == Bidi::NSM) c[i] = i && (opens_isolate(c[i - 1]) || c[i - 1] == Bidi::PDI) ? Bidi::ON : i ? c[i - 1] : before;
    }
    Bidi letter = s.before;
    for (Bidi &b : c) {
        if (b == Bidi::L || b == Bidi::R || b == Bidi::AL) letter = b;
        if (b == Bidi::EN && letter == Bidi::AL) b = Bidi::AN;
    }
    for (Bidi &b : c) if (b == Bidi::AL) b = Bidi::R;
    for (std::size_t i = 1; i + 1 < n; i++) { // one separator between two numbers
        if (c[i - 1] != c[i + 1]) continue;
        if (c[i - 1] == Bidi::EN && (c[i] == Bidi::ES || c[i] == Bidi::CS)) c[i] = Bidi::EN;
        if (c[i - 1] == Bidi::AN && c[i] == Bidi::CS) c[i] = Bidi::AN;
    }
    for (std::size_t from = 0, to; from < n; from = to) { // signs such as % and $
        to = from + 1;
        if (c[from] != Bidi::ET) continue;
        while (to < n && c[to] == Bidi::ET) to++;
        if ((from && c[from - 1] == Bidi::EN) || (to < n && c[to] == Bidi::EN)) std::fill(c.begin() + static_cast<std::ptrdiff_t>(from), c.begin() + static_cast<std::ptrdiff_t>(to), Bidi::EN);
    }
    letter = s.before;
    for (Bidi &b : c) {
        if (b == Bidi::ES || b == Bidi::ET || b == Bidi::CS) b = Bidi::ON;
        if (b == Bidi::L || b == Bidi::R) letter = b;
        if (b == Bidi::EN && letter == Bidi::L) b = Bidi::L;
    }
}

Bidi strong(Bidi b) { return b == Bidi::L ? Bidi::L : b == Bidi::R || b == Bidi::EN || b == Bidi::AN ? Bidi::R : Bidi::ON; }

// Rule N0: both brackets of a pair run as what is in them or before them.
void resolve_brackets(const Sequence &s, Classes &c, std::u32string_view line, const Classes &original) {
    struct Open { char32_t other; std::size_t at; };
    std::vector<Open> open;
    std::vector<std::pair<std::size_t, std::size_t>> pairs;
    auto same = [](char32_t b) { return b == 0x2329 ? U'\u3008' : b == 0x232a ? U'\u3009' : b; };
    for (std::size_t i = 0; i < c.size(); i++) {
        if (c[i] != Bidi::ON) continue;
        bool opens = false;
        char32_t here = line[s.places[i]], other = other_bracket(here, opens);
        if (!other) continue;
        if (opens) {
            if (open.size() == 63) break;
            open.push_back({same(other), i});
        } else {
            for (std::size_t k = open.size(); k--;) {
                if (open[k].other != same(here)) continue;
                pairs.push_back({open[k].at, i});
                open.resize(k);
                break;
            }
        }
    }
    std::sort(pairs.begin(), pairs.end());
    Bidi own = s.level & 1 ? Bidi::R : Bidi::L;
    for (auto [from, to] : pairs) {
        bool with = false, against = false;
        for (std::size_t i = from + 1; i < to && !with; i++) {
            Bidi b = strong(c[i]);
            with = b == own;
            against |= b != Bidi::ON;
        }
        if (!with && !against) continue;
        Bidi result = own;
        if (!with) {
            Bidi before = s.before;
            for (std::size_t i = from; i--;)
                if (strong(c[i]) != Bidi::ON) { before = strong(c[i]); break; }
            if (before != own) result = before;
        }
        for (std::size_t i : {from, to}) {
            c[i] = result;
            for (std::size_t k = i + 1; k < c.size() && original[s.places[k]] == Bidi::NSM; k++) c[k] = result; // marks on it
        }
    }
}

// Rules N1 and N2: spaces and signs run as the text around them, if that is one way.
void resolve_neutral(const Sequence &s, Classes &c) {
    Bidi own = s.level & 1 ? Bidi::R : Bidi::L;
    for (std::size_t from = 0, to; from < c.size(); from = to) {
        to = from + 1;
        if (!is_neutral(c[from])) continue;
        while (to < c.size() && is_neutral(c[to])) to++;
        Bidi before = from ? strong(c[from - 1]) : s.before, after = to < c.size() ? strong(c[to]) : s.after;
        std::fill(c.begin() + static_cast<std::ptrdiff_t>(from), c.begin() + static_cast<std::ptrdiff_t>(to), before == after ? before : own);
    }
}

} // namespace

bool runs_left(std::u32string_view text, bool otherwise) {
    Classes classes;
    for (char32_t c : text) classes.push_back(about(c).bidi);
    int first = first_letter(classes, match_isolates(classes), 0, classes.size());
    return first < 0 ? otherwise : first == 1;
}

std::vector<std::uint8_t> levels(std::u32string_view line, bool to_the_left) {
    std::uint8_t base = to_the_left;
    Classes original;
    for (char32_t c : line) original.push_back(about(c).bidi);
    Classes classes = original;
    std::vector<std::uint8_t> levels(line.size(), base);
    std::vector<std::size_t> other = match_isolates(original);
    find_levels(classes, other, base, levels);
    for (const Sequence &s : find_sequences(original, other, levels, base)) {
        Classes c;
        for (std::size_t i : s.places) c.push_back(classes[i]);
        resolve_numbers(s, c);
        resolve_brackets(s, c, line, original);
        resolve_neutral(s, c);
        for (std::size_t i = 0; i < c.size(); i++) {
            std::uint8_t &level = levels[s.places[i]];
            if (level & 1) level = static_cast<std::uint8_t>(level + (c[i] != Bidi::R));
            else level = static_cast<std::uint8_t>(level + (c[i] == Bidi::R ? 1 : c[i] == Bidi::L ? 0 : 2));
        }
    }
    // Spaces at the end and before tabs belong to the line itself (rule L1).
    bool at_end = true;
    for (std::size_t i = line.size(); i--;) {
        Bidi b = original[i];
        if (b == Bidi::S || b == Bidi::B) at_end = true;
        else if (b != Bidi::WS && !opens_isolate(b) && b != Bidi::PDI && !is_removed(b)) at_end = false;
        if (at_end) levels[i] = base;
    }
    for (std::size_t i = 0; i < line.size(); i++)
        if (is_removed(original[i])) levels[i] = i ? levels[i - 1] : base; // so that they do not cut text into parts
    return levels;
}

std::vector<std::size_t> visual_order(const std::vector<std::uint8_t> &levels) {
    std::vector<std::size_t> order(levels.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    if (levels.empty()) return order;
    for (int level = *std::max_element(levels.begin(), levels.end()); level > 0; level--)
        for (std::size_t from = 0, to; from < levels.size(); from = to) {
            to = from + 1;
            if (levels[from] < level) continue;
            while (to < levels.size() && levels[to] >= level) to++;
            std::reverse(order.begin() + static_cast<std::ptrdiff_t>(from), order.begin() + static_cast<std::ptrdiff_t>(to));
        }
    return order;
}

} // namespace gesso::font

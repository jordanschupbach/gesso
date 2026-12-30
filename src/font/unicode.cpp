#include "unicode.h"
#include "characters.h"
#include <algorithm>
#include <iterator>

namespace gesso::font {

Character about(char32_t c) {
    const CharacterRange &r = *(std::upper_bound(std::begin(character_ranges), std::end(character_ranges), c,
                                                 [](char32_t x, const CharacterRange &range) { return x < range.first; }) - 1);
    return {tag(script_names[r.script]), static_cast<Kind>(r.kind), r.combining, static_cast<Bidi>(r.bidi),
            static_cast<Joining>(r.joining), static_cast<Role>(r.role), static_cast<Slot>(r.slot), static_cast<Part>(r.part), r.picture};
}

bool is_ignorable(char32_t c) {
    if (c < 0xad) return false;
    auto in = [&](char32_t first, char32_t last) { return c >= first && c <= last; };
    return c == 0xad || c == 0x34f || c == 0x61c || in(0x17b4, 0x17b5) || in(0x180b, 0x180f) || in(0x200b, 0x200f) || in(0x202a, 0x202e) ||
           in(0x2060, 0x206f) || in(0xfe00, 0xfe0f) || c == 0xfeff || in(0xfff0, 0xfff8) || in(0x1d173, 0x1d17a) || in(0xe0000, 0xe0fff);
}

// Korean syllables are composed by a rule: 19 * 21 * 28 of them from here on.
constexpr char32_t hangul = 0xac00;

bool split(char32_t c, char32_t &a, char32_t &b) {
    if (c < 0xc0) return false;
    if (c >= hangul && c < hangul + 11172) {
        char32_t i = c - hangul;
        a = i % 28 ? c - i % 28 : 0x1100 + i / 588;
        b = i % 28 ? 0x11a7 + i % 28 : 0x1161 + i % 588 / 28;
        return true;
    }
    auto found = std::lower_bound(std::begin(character_parts), std::end(character_parts), c, [](const CharacterParts &p, char32_t x) { return p.whole < x; });
    if (found == std::end(character_parts) || found->whole != c) return false;
    a = found->a;
    b = found->b;
    return true;
}

char32_t joined(char32_t a, char32_t b) {
    if (a >= 0x1100 && a < 0x1113 && b >= 0x1161 && b < 0x1176) return hangul + ((a - 0x1100) * 21 + (b - 0x1161)) * 28;
    if (a >= hangul && a < hangul + 11172 && (a - hangul) % 28 == 0 && b > 0x11a7 && b < 0x11c3) return a + (b - 0x11a7);
    auto before = [&](std::uint16_t i, char32_t) { const CharacterParts &p = character_parts[i]; return p.a != a ? p.a < a : p.b < b; };
    auto found = std::lower_bound(std::begin(parts_in_order), std::end(parts_in_order), a, before);
    if (found == std::end(parts_in_order)) return 0;
    const CharacterParts &p = character_parts[*found];
    return p.a == a && p.b == b ? p.whole : 0;
}

static char32_t partner(const CharacterPair *first, const CharacterPair *last, char32_t c, bool &opens) {
    auto found = std::lower_bound(first, last, c, [](const CharacterPair &p, char32_t x) { return p.one < x; });
    if (found == last || found->one != c) return 0;
    opens = found->opens;
    return found->other;
}

char32_t mirrored(char32_t c) {
    bool opens;
    char32_t other = c < 0x28 ? 0 : partner(std::begin(mirrored_pairs), std::end(mirrored_pairs), c, opens);
    return other ? other : c;
}

char32_t other_bracket(char32_t c, bool &opens) {
    return c < 0x28 ? 0 : partner(std::begin(bracket_pairs), std::end(bracket_pairs), c, opens);
}

} // namespace gesso::font

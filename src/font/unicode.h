// What Unicode says about characters, as far as laying out text needs it.
#pragma once
#include <cstdint>

namespace gesso::font {

// Four letters as one number, as fonts name their tables, scripts and features.
constexpr std::uint32_t tag(const char *t) {
    auto letter = [&](int i) { return static_cast<std::uint32_t>(static_cast<unsigned char>(t[i])); };
    return letter(0) << 24 | letter(1) << 16 | letter(2) << 8 | letter(3);
}

enum class Kind : std::uint8_t { other, letter, digit, space, format, spacing_mark, nonspacing_mark };

// How it behaves in text that runs both ways, with the names of the Unicode standard.
enum class Bidi : std::uint8_t { L, R, AL, EN, ES, ET, AN, CS, NSM, BN, B, S, WS, ON, LRE, LRO, RLE, RLO, PDF, LRI, RLI, FSI, PDI };

// How it joins its neighbors in Arabic and similar scripts. Two groups of Syriac letters
// have rules of their own.
enum class Joining : std::uint8_t { none, left, right, both, alaph, dalath, transparent };

// The roles of characters in the syllables of Indian scripts, Khmer and Burmese.
enum class Role : std::uint8_t {
    other, consonant, vowel, nukta, virama, non_joiner, joiner, matra, modifier, accent, placeholder,
    dotted_circle, register_shifter, matra_after, repha, ra, medial, symbol, with_stacker, modifier_alone,
    vowel_above, vowel_below, vowel_left, vowel_right, // from here on, only in Khmer and Burmese
    robat, khmer_sign, khmer_last,
    asat, medial_ya, medial_ra, medial_wa, medial_ha, medial_la, tone, variation
};

// The same for scripts that share the rules of the "universal shaping engine", with the names
// of its specification: other, base, number, halant, medial and final consonants, vowels ...
// With them is where they go: above, below, after (post) or before (pre) the base.
enum class Part : std::uint8_t {
    O, B, N, GB, CGJ, SUB, H, HN, ZWNJ, WJ, R, CS, IS, Sk, G, J, SB, SE, HVM, HM, HR, RK, CMAbv, CMBlw, SMAbv, SMBlw,
    FAbv, FBlw, FPst, FMAbv, FMBlw, FMPst, MAbv, MBlw, MPst, MPre, VAbv, VBlw, VPst, VPre, VMAbv, VMBlw, VMPst, VMPre,
    first_after_base = FAbv, last_after_base = VMPre
};

// The places in such a syllable, in their order.
enum class Slot : std::uint8_t {
    start, reph, before_matra, before, base, after_main, above, before_below, below, after_below, before_after, after, last, modifier, end
};

struct Character {
    std::uint32_t script; // as tag("Arab"); "Zyyy" if common to several, "Zinh" if as the character before
    Kind kind;
    std::uint8_t combining; // the order of marks after a letter; 0: keeps its place
    Bidi bidi;
    Joining joining;
    Role role;
    Slot slot;
    Part part;
    std::uint8_t picture; // an emoji: 1 if usually drawn as text, 2 if in color

    bool is_mark() const { return kind >= Kind::spacing_mark; }
};

Character about(char32_t c);

// Says how to treat its neighbors, but is not visible itself.
bool is_ignorable(char32_t c);

// An accented letter as a letter and an accent, which can be 0; false if it has no parts.
bool split(char32_t c, char32_t &a, char32_t &b);
char32_t joined(char32_t a, char32_t b); // the reverse, or 0

char32_t mirrored(char32_t c); // the character that looks like this one in a mirror, or c

// For brackets: the other one of the pair, and which one this is; 0 for all others.
char32_t other_bracket(char32_t c, bool &opens);

} // namespace gesso::font

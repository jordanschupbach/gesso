// Writes src/font/characters.h for "make characters", from the folder with the data files of
// the Unicode standard, and one with what the makers of the universal shaping engine add to them.
#include "font/unicode.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

using namespace gesso::font;

static std::string folder, additions;
constexpr char32_t all = 0x110000;

static std::string trimmed(const std::string &s) {
    std::size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == s.npos ? "" : s.substr(a, b - a + 1);
}

// Calls visit(first, last, fields) for each line of a file. With missing, also for those
// that say what characters without an own line have.
using Visit = std::function<void(char32_t, char32_t, const std::vector<std::string> &)>;
static void read(const std::string &name, const Visit &visit, bool missing = false) {
    std::ifstream file(name.find("-Additional") == name.npos ? folder + "/" + name : additions + "/" + name);
    if (!file) { std::cerr << "cannot read " << name << "\n"; std::exit(1); }
    const std::string mark = "# @missing: ";
    for (std::string line; std::getline(file, line);) {
        if (missing && line.starts_with(mark)) line = line.substr(mark.size());
        line = line.substr(0, line.find('#'));
        for (std::size_t at; (at = line.find("\u00a0")) != line.npos;) line.replace(at, 2, " "); // in one of the additions
        std::vector<std::string> fields;
        std::istringstream in(line);
        for (std::string f; std::getline(in, f, ';');) fields.push_back(trimmed(f));
        if (fields.size() < 2 || fields[0].empty() || !std::isxdigit(static_cast<unsigned char>(fields[0][0]))) continue;
        std::size_t dots = fields[0].find("..");
        char32_t first = static_cast<char32_t>(std::stoul(fields[0], nullptr, 16));
        visit(first, dots == std::string::npos ? first : static_cast<char32_t>(std::stoul(fields[0].substr(dots + 2), nullptr, 16)), fields);
    }
}

template <class T> static T named(const std::map<std::string, T> &names, const std::string &name, T otherwise) {
    auto found = names.find(name);
    return found == names.end() ? otherwise : found->second;
}

struct Properties {
    std::string script = "Zyyy", general = "Cn", block, syllabic, positional;
    std::string universal_syllabic = "Other", universal_positional = "NA"; // with the additions
    std::string joining_type;
    bool ignorable = false, in_data = false;
    int combining = 0;
    Bidi bidi = Bidi::L;
    Joining joining = Joining::none;
    bool has_joining = false;
    Role role = Role::other;
    Slot slot = Slot::end;
    Part part = Part::O;
    int picture = 0;
};

// Marks are put into the order that fonts expect, which is not quite the one of Unicode.
static int combining(char32_t c, int in_unicode) {
    if (c == 0x1a60 || c == 0xfc6) return 254; // after all others
    if (c == 0xf39) return 127;
    static const std::map<int, int> other = {
        {10, 22}, {11, 15}, {12, 16}, {13, 17}, {14, 23}, {15, 18}, {16, 19}, {17, 20}, {18, 21}, {19, 14}, {20, 24}, {21, 12}, {22, 25}, {23, 13}, {24, 10}, {25, 11}, // Hebrew
        {27, 28}, {28, 29}, {29, 30}, {30, 31}, {31, 32}, {32, 33}, {33, 27}, // Arabic: the shadda first
        {84, 4}, {91, 5}, {103, 3}, {130, 132}, {132, 131}};
    auto found = other.find(in_unicode);
    return found == other.end() ? in_unicode : found->second;
}

static Slot place_of_matra(char32_t c, const std::string &script, const std::string &where) {
    static const std::set<std::string> before = {"Left", "Visual_Order_Left"}, above = {"Top", "Top_And_Left"},
                                       below = {"Bottom", "Top_And_Bottom", "Top_And_Bottom_And_Left"};
    if (before.contains(where)) return Slot::before_matra;
    if (above.contains(where)) {
        static const std::map<std::string, Slot> slots = {{"Guru", Slot::last}, {"Orya", Slot::after_main}, {"Telu", Slot::before_below}, {"Knda", Slot::before_below}};
        return named(slots, script, Slot::after_below);
    }
    if (below.contains(where)) {
        static const std::map<std::string, Slot> slots = {{"Guru", Slot::last}, {"Gujr", Slot::last}, {"Taml", Slot::last}, {"Mlym", Slot::last}, {"Telu", Slot::before_below}, {"Knda", Slot::before_below}};
        return named(slots, script, Slot::after_below);
    }
    if (script == "Telu") return c <= 0xc42 ? Slot::before_below : Slot::after_below;
    if (script == "Knda") return c < 0xcc3 || c > 0xcd6 ? Slot::before_below : Slot::after_below;
    static const std::set<std::string> last = {"Beng", "Guru", "Gujr", "Orya", "Taml", "Mlym"};
    return last.contains(script) ? Slot::last : Slot::after_below;
}

static void set_role(char32_t c, Properties &p) {
    static const std::map<std::string, Role> roles = {
        {"Avagraha", Role::symbol}, {"Bindu", Role::modifier}, {"Cantillation_Mark", Role::accent}, {"Consonant", Role::consonant},
        {"Consonant_Dead", Role::consonant}, {"Consonant_Final", Role::medial}, {"Consonant_Head_Letter", Role::consonant},
        {"Consonant_Initial_Postfixed", Role::consonant}, {"Consonant_Killer", Role::matra}, {"Consonant_Medial", Role::medial},
        {"Consonant_Placeholder", Role::placeholder}, {"Consonant_Preceding_Repha", Role::repha}, {"Consonant_Subjoined", Role::medial},
        {"Consonant_Succeeding_Repha", Role::medial}, {"Consonant_With_Stacker", Role::with_stacker}, {"Gemination_Mark", Role::modifier},
        {"Invisible_Stacker", Role::virama}, {"Joiner", Role::joiner}, {"Non_Joiner", Role::non_joiner}, {"Nukta", Role::nukta},
        {"Number", Role::placeholder}, {"Number_Joiner", Role::placeholder}, {"Brahmi_Joining_Number", Role::placeholder},
        {"Pure_Killer", Role::matra}, {"Register_Shifter", Role::register_shifter}, {"Syllable_Modifier", Role::modifier},
        {"Tone_Mark", Role::nukta}, {"Virama", Role::virama}, {"Visarga", Role::modifier}, {"Vowel", Role::vowel},
        {"Vowel_Dependent", Role::matra}, {"Vowel_Independent", Role::vowel}};
    auto in = [&](char32_t first, char32_t last) { return c >= first && c <= last; };
    if (!in(0, 0xff) && !in(0x900, 0xd7f) && !in(0x1cd0, 0x1cff) && !in(0x2000, 0x209f) && !in(0xa8e0, 0xa8ff) && !in(0x11301, 0x1133c) && !in(0x25cc, 0x25fe) &&
        !in(0x1000, 0x109f) && !in(0x1780, 0x17ff) && !in(0xa9e0, 0xa9ff) && !in(0xaa60, 0xaa7f) && !in(0x116d0, 0x116ff) && !in(0xfe00, 0xfe0f)) return;
    if (!in(0x11301, 0x1133c)) p.role = named(roles, p.syllabic, Role::other);
    if (p.role == Role::modifier && (p.positional.empty() || p.positional == "NA" || p.positional == "Not_Applicable")) p.role = Role::modifier_alone;
    // What the data does not say, as fonts are made for it.
    static const std::map<char32_t, Role> special = {
        {0x930, Role::ra}, {0x9b0, Role::ra}, {0x9f0, Role::ra}, {0xa30, Role::ra}, {0xab0, Role::ra}, {0xb30, Role::ra}, {0xbb0, Role::ra},
        {0xc30, Role::ra}, {0xcb0, Role::ra}, {0xd30, Role::ra}, {0x953, Role::modifier}, {0x954, Role::modifier}, {0xa40, Role::matra_after},
        {0xa72, Role::consonant}, {0xa73, Role::consonant}, {0xa51, Role::matra}, {0x1ced, Role::accent}, {0x11301, Role::modifier}, {0x11302, Role::modifier},
        {0x11303, Role::modifier}, {0x1133b, Role::nukta}, {0x1133c, Role::nukta}, {0xafb, Role::nukta}, {0xb55, Role::nukta},
        {0x9fc, Role::placeholder}, {0xc80, Role::placeholder}, {0xd04, Role::placeholder}, {0x2015, Role::placeholder}, {0x2022, Role::placeholder},
        {0x25fb, Role::placeholder}, {0x25fc, Role::placeholder}, {0x25fd, Role::placeholder}, {0x25fe, Role::placeholder}, {0x25cc, Role::dotted_circle}};
    if (auto s = special.find(c); s != special.end()) p.role = s->second;
    if (in(0x1ce2, 0x1ce8)) p.role = Role::accent;
    if (p.role == Role::matra && (p.script == "Khmr" || p.script == "Mymr"))
        p.role = p.positional == "Left" ? Role::vowel_left : p.positional == "Top" || p.positional == "Top_And_Left" ? Role::vowel_above
               : p.positional == "Bottom" || p.positional == "Top_And_Bottom" || p.positional == "Top_And_Bottom_And_Left" ? Role::vowel_below : Role::vowel_right;
    static const std::map<Role, std::set<char32_t>> of_khmer_and_burmese = {
        {Role::ra, {0x179a, 0x1004, 0x101b, 0x105a}}, {Role::robat, {0x17c9, 0x17ca, 0x17cc}}, {Role::khmer_sign, {0x17c6, 0x17cb, 0x17cd, 0x17ce, 0x17cf, 0x17d0, 0x17d1}},
        {Role::khmer_last, {0x17c7, 0x17c8, 0x17d3, 0x17dd}}, {Role::placeholder, {0x17d9, 0x104a}}, {Role::consonant, {0x104e}}, {Role::accent, {0x1032, 0x1036}},
        {Role::asat, {0x103a}}, {Role::medial_ha, {0x103e}}, {Role::medial_la, {0x1060}}, {Role::medial_ra, {0x103c}}, {Role::medial_wa, {0x103d, 0x1082}},
        {Role::medial_ya, {0x103b, 0x105e, 0x105f}}, {Role::tone, {0x1063, 0x1064, 0x1069, 0x106a, 0x106b, 0x106c, 0x106d, 0xaa7b}},
        {Role::modifier, {0x1038, 0x1087, 0x1088, 0x1089, 0x108a, 0x108b, 0x108c, 0x108d, 0x108f, 0x109a, 0x109b, 0x109c}}};
    for (auto &[role, set] : of_khmer_and_burmese) if (set.contains(c)) p.role = role;
    if (in(0xfe00, 0xfe0f)) p.role = Role::variation;
    if (in(0xa8f2, 0xa8f7) || in(0x1ce9, 0x1cec) || in(0x1cee, 0x1cf1)) p.role = Role::symbol;

    switch (p.role) {
    case Role::consonant: case Role::with_stacker: case Role::ra: case Role::medial: case Role::vowel: case Role::placeholder: case Role::dotted_circle:
        p.slot = Slot::base; break;
    case Role::matra: case Role::matra_after:
        p.slot = c == 0xa51 ? Slot::below : place_of_matra(c, p.script, p.positional); break;
    case Role::modifier: case Role::modifier_alone: case Role::accent: case Role::symbol:
        p.slot = c == 0xb01 ? Slot::before_below : Slot::modifier; break;
    default: break;
    }
}

// Which part of a syllable a character is, by the specification of the universal shaping engine.
static Part part_of(char32_t c, const Properties &p) {
    static const std::set<std::string> others = {"Arab", "Laoo", "Samr", "Syrc", "Thai"}; // have their own rules
    if (!p.in_data || others.contains(p.script)) return Part::O;
    std::string kind = p.universal_syllabic, where = p.universal_positional;
    if ((c >= 0xf18 && c <= 0xf19) || (c >= 0xf3e && c <= 0xf3f)) kind = "Vowel_Dependent";
    if (c >= 0x1ce2 && c <= 0x1ce8) kind = "Cantillation_Mark";
    if (c == 0x1ced) kind = "Tone_Mark";
    if (c == 0x11302 || c == 0x11303 || c == 0x114c1) where = "Top";
    const bool letter = p.general == "Lo", mark = p.general == "Mc" || p.general == "Me" || p.general == "Mn";
    auto is = [&](std::initializer_list<const char *> kinds) { return std::any_of(kinds.begin(), kinds.end(), [&](const char *k) { return kind == k; }); };
    auto at = [&](std::initializer_list<const char *> places) { return std::any_of(places.begin(), places.end(), [&](const char *k) { return where == k; }); };
    auto put = [&](Part above, Part below, Part after, Part before) {
        if (at({"Top", "Top_And_Bottom", "Top_And_Bottom_And_Right", "Top_And_Right"})) return above;
        if (at({"Bottom", "Overstruck", "Bottom_And_Right", "Bottom_And_Left"})) return below;
        if (at({"Left", "Top_And_Left", "Top_And_Left_And_Right", "Left_And_Right", "Top_And_Bottom_And_Left"})) return before;
        return after;
    };
    if (is({"Joiner"}) || (p.ignorable && mark)) return Part::CGJ;
    if (is({"Number", "Consonant", "Consonant_Head_Letter", "Tone_Letter", "Vowel_Independent"}) || p.joining_type == "C" || p.joining_type == "D" || p.joining_type == "L" || p.joining_type == "R" ||
        (letter && is({"Avagraha", "Bindu", "Consonant_Final", "Consonant_Medial", "Consonant_Subjoined", "Vowel", "Vowel_Dependent"}))) return Part::B;
    if (is({"Brahmi_Joining_Number"})) return Part::N;
    if (is({"Consonant_Placeholder"}) || c == 0x2015 || c == 0x2022 || (c >= 0x25fb && c <= 0x25fe)) return Part::GB;
    if (is({"Consonant_Final", "Consonant_Succeeding_Repha"})) return put(Part::FAbv, Part::FBlw, Part::FPst, Part::FPst);
    if (is({"Syllable_Modifier", "Consonant_Final_Modifier"})) return put(Part::FMAbv, Part::FMBlw, Part::FMPst, Part::FMPst);
    if (is({"Consonant_Medial", "Consonant_Initial_Postfixed"})) return put(Part::MAbv, Part::MBlw, Part::MPst, Part::MPre);
    if (is({"Nukta", "Gemination_Mark", "Consonant_Killer"})) return put(Part::CMAbv, Part::CMBlw, Part::CMBlw, Part::CMBlw);
    if (is({"Consonant_Subjoined"})) return Part::SUB;
    if (is({"Consonant_With_Stacker"})) return Part::CS;
    if (c == 0xdca) return Part::HVM;
    if (c == 0x1a60) return Part::Sk;
    if (is({"Virama"})) return Part::H;
    if (is({"Number_Joiner"})) return Part::HN;
    if (is({"Hieroglyph"})) return Part::G;
    if (is({"Hieroglyph_Joiner"})) return Part::J;
    if (is({"Hieroglyph_Mirror"})) return Part::HR;
    if (is({"Hieroglyph_Modifier"})) return Part::HM;
    if (is({"Hieroglyph_Mark_Begin", "Hieroglyph_Segment_Begin"})) return Part::SB;
    if (is({"Hieroglyph_Mark_End", "Hieroglyph_Segment_End"})) return Part::SE;
    if (is({"Invisible_Stacker"})) return Part::IS;
    if (is({"Non_Joiner"})) return Part::ZWNJ;
    if (is({"Reordering_Killer"})) return Part::RK;
    if (is({"Consonant_Preceding_Repha", "Consonant_Prefixed"})) return Part::R;
    if (is({"Symbol_Modifier"})) return put(Part::SMAbv, Part::SMBlw, Part::SMBlw, Part::SMBlw);
    if (is({"Pure_Killer", "Vowel", "Vowel_Dependent"})) return put(Part::VAbv, Part::VBlw, Part::VPst, Part::VPre);
    if (is({"Tone_Mark", "Cantillation_Mark", "Register_Shifter", "Visarga", "Bindu"})) return put(Part::VMAbv, Part::VMBlw, Part::VMPst, Part::VMPre);
    static const std::set<char32_t> fillers = {0x115f, 0x1160, 0x3164, 0xffa0, 0x1bca0, 0x1bca1, 0x1bca2, 0x1bca3};
    if ((p.ignorable && kind == "Other" && !fillers.contains(c)) || p.general == "Cn") return Part::WJ;
    return Part::O;
}

int main(int, char **argv) {
    folder = argv[1];
    additions = argv[2];
    std::vector<Properties> characters(all);
    auto range = [&](char32_t first, char32_t last, auto set) { for (char32_t c = first; c <= last && c < all; c++) set(characters[c]); };

    std::map<std::string, std::string> scripts; // Arabic: Arab
    std::ifstream aliases(folder + "/PropertyValueAliases.txt");
    for (std::string line; std::getline(aliases, line);)
        if (line.starts_with("sc ;")) {
            std::istringstream in(line.substr(4));
            std::string code, semicolon, name;
            in >> code >> semicolon >> name;
            scripts[name] = code;
        }
    read("Scripts.txt", [&](char32_t a, char32_t b, const auto &f) { range(a, b, [&](Properties &p) { p.script = scripts.at(f[1]); }); });
    read("extracted/DerivedGeneralCategory.txt", [&](char32_t a, char32_t b, const auto &f) { range(a, b, [&](Properties &p) { p.general = f[1]; }); });
    read("extracted/DerivedCombiningClass.txt", [&](char32_t a, char32_t b, const auto &f) { for (char32_t c = a; c <= b; c++) characters[c].combining = combining(c, std::stoi(f[1])); });
    read("IndicSyllabicCategory.txt", [&](char32_t a, char32_t b, const auto &f) { range(a, b, [&](Properties &p) { p.syllabic = f[1]; }); });
    read("IndicPositionalCategory.txt", [&](char32_t a, char32_t b, const auto &f) { range(a, b, [&](Properties &p) { p.positional = f[1]; }); });

    range(0, all - 1, [&](Properties &p) {
        if (!p.syllabic.empty()) p.universal_syllabic = p.syllabic, p.in_data = true;
        if (!p.positional.empty()) p.universal_positional = p.positional, p.in_data = true;
    });
    read("IndicSyllabicCategory-Additional.txt", [&](char32_t a, char32_t b, const auto &f) { range(a, b, [&](Properties &p) { p.universal_syllabic = f[1]; p.in_data = true; }); });
    read("IndicPositionalCategory-Additional.txt", [&](char32_t a, char32_t b, const auto &f) { range(a, b, [&](Properties &p) { p.universal_positional = f[1]; p.in_data = true; }); });
    read("DerivedCoreProperties.txt", [&](char32_t a, char32_t b, const auto &f) { if (f[1] == "Default_Ignorable_Code_Point") range(a, b, [&](Properties &p) { p.ignorable = p.in_data = true; }); });

    std::map<std::string, Bidi> bidi = {{"Left_To_Right", Bidi::L}, {"Right_To_Left", Bidi::R}, {"Arabic_Letter", Bidi::AL}, {"European_Terminator", Bidi::ET}};
    const char *names[] = {"L", "R", "AL", "EN", "ES", "ET", "AN", "CS", "NSM", "BN", "B", "S", "WS", "ON", "LRE", "LRO", "RLE", "RLO", "PDF", "LRI", "RLI", "FSI", "PDI"};
    for (int i = 0; i < 23; i++) bidi[names[i]] = static_cast<Bidi>(i);
    for (bool missing : {true, false}) // first what is true if nothing else is said
        read("extracted/DerivedBidiClass.txt", [&](char32_t a, char32_t b, const auto &f) {
            range(a, b, [&](Properties &p) { p.bidi = bidi.at(f[1]); });
        }, missing);

    read("emoji/emoji-data.txt", [&](char32_t a, char32_t b, const auto &f) {
        if (int level = f[1] == "Emoji" ? 1 : f[1] == "Emoji_Presentation" ? 2 : 0) range(a, b, [&](Properties &p) { p.picture = std::max(p.picture, level); });
    });
    read("ArabicShaping.txt", [&](char32_t a, char32_t b, const auto &f) {
        static const std::map<std::string, Joining> joining = {{"U", Joining::none}, {"L", Joining::left}, {"R", Joining::right}, {"D", Joining::both}, {"C", Joining::both}, {"T", Joining::transparent}};
        Joining j = f[3] == "ALAPH" ? Joining::alaph : f[3] == "DALATH RISH" ? Joining::dalath : joining.at(f[2]);
        range(a, b, [&](Properties &p) { p.joining = j; p.has_joining = p.in_data = true; p.joining_type = f[2]; });
    });

    auto kind = [](const std::string &g) {
        if (g == "Mn") return Kind::nonspacing_mark;
        if (g == "Mc" || g == "Me") return Kind::spacing_mark;
        if (g == "Cf") return Kind::format;
        if (g == "Zs") return Kind::space;
        if (g == "Nd") return Kind::digit;
        return g[0] == 'L' ? Kind::letter : Kind::other;
    };
    std::vector<std::string> used = {"Zyyy", "Zinh"};
    std::map<std::string, int> number = {{"Zyyy", 0}, {"Zinh", 1}};
    std::printf("// Made by \"make characters\" from the data files of the Unicode standard.\n#pragma once\n#include <cstdint>\n\nnamespace gesso::font {\n\n"
                "struct CharacterRange { // up to the first one of the next\n    char32_t first;\n    std::uint8_t script, kind, combining, bidi, joining, role, slot, part, picture;\n};\nconstexpr CharacterRange character_ranges[] = {");
    std::tuple<int, int, int, int, int, int, int, int, int> last{-1, 0, 0, 0, 0, 0, 0, 0, 0};
    int n = 0;
    for (char32_t c = 0; c < all; c++) {
        Properties &p = characters[c];
        set_role(c, p);
        p.part = part_of(c, p);
        if (!number.contains(p.script)) { number[p.script] = static_cast<int>(used.size()); used.push_back(p.script); }
        if (!p.has_joining && (p.general == "Mn" || p.general == "Me" || p.general == "Cf")) p.joining = Joining::transparent;
        std::tuple now{number[p.script], static_cast<int>(kind(p.general)), p.combining, static_cast<int>(p.bidi), static_cast<int>(p.joining), static_cast<int>(p.role), static_cast<int>(p.slot), static_cast<int>(p.part), p.picture};
        if (now == last) continue;
        last = now;
        auto [script, k, combine, b, j, role, slot, part, picture] = now;
        std::printf("%s{0x%x,%d,%d,%d,%d,%d,%d,%d,%d,%d},", n++ % 6 ? "" : "\n", static_cast<unsigned>(c), script, k, combine, b, j, role, slot, part, picture);
    }
    std::printf("\n};\n\nconstexpr char script_names[][5] = {");
    for (std::size_t i = 0; i < used.size(); i++) std::printf("%s\"%s\",", i % 20 ? "" : "\n", used[i].c_str());

    std::set<char32_t> excluded; // these are only taken apart, not put together
    read("DerivedNormalizationProps.txt", [&](char32_t a, char32_t b, const auto &f) { if (f[1] == "Full_Composition_Exclusion") for (char32_t c = a; c <= b; c++) excluded.insert(c); });
    std::printf("\n};\n\n// Accented letters and what they consist of.\nstruct CharacterParts {\n    char32_t whole, a, b;\n};\nconstexpr CharacterParts character_parts[] = {");
    std::map<std::pair<unsigned long, unsigned long>, int> order;
    n = 0;
    std::ifstream data(folder + "/UnicodeData.txt");
    for (std::string line; std::getline(data, line);) {
        std::istringstream in(line);
        std::string code, parts;
        std::getline(in, code, ';');
        for (int i = 0; i < 5; i++) std::getline(in, parts, ';');
        if (parts.empty() || parts[0] == '<') continue;
        std::size_t space = parts.find(' ');
        unsigned long whole = std::stoul(code, nullptr, 16), a = std::stoul(parts, nullptr, 16), b = space == parts.npos ? 0 : std::stoul(parts.substr(space), nullptr, 16);
        if (b && !excluded.contains(static_cast<char32_t>(whole))) order[{a, b}] = n;
        std::printf("%s{0x%lx,0x%lx,0x%lx},", n++ % 6 ? "" : "\n", whole, a, b);
    }
    std::printf("\n};\n// Those that are also put together, in the order of their parts.\nconstexpr std::uint16_t parts_in_order[] = {");
    n = 0;
    for (auto &[parts, i] : order) std::printf("%s%d,", n++ % 24 ? "" : "\n", i);

    std::printf("\n};\n\nstruct CharacterPair {\n    char32_t one, other;\n    bool opens; // of brackets\n};\nconstexpr CharacterPair mirrored_pairs[] = {");
    n = 0;
    read("BidiMirroring.txt", [&](char32_t c, char32_t, const auto &f) { std::printf("%s{0x%x,0x%s,0},", n++ % 6 ? "" : "\n", static_cast<unsigned>(c), f[1].c_str()); });
    std::printf("\n};\nconstexpr CharacterPair bracket_pairs[] = {");
    n = 0;
    read("BidiBrackets.txt", [&](char32_t c, char32_t, const auto &f) { std::printf("%s{0x%x,0x%s,%d},", n++ % 6 ? "" : "\n", static_cast<unsigned>(c), f[1].c_str(), f[2] == "o"); });
    std::printf("\n};\n\n} // namespace gesso::font\n");
}

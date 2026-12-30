// Writes src/window/symbols.h for "make symbols": the names of symbols in the given header
// of X11, with what libxkbcommon knows about them, and the sequences in a Compose file.
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <xkbcommon/xkbcommon-compose.h>
#include <xkbcommon/xkbcommon.h>

static std::string utf8(char32_t c) {
    char s[8];
    xkb_keysym_to_utf8(c < 0x100 ? c : 0x1000000 | c, s, sizeof s);
    return s;
}

int main(int, char **argv) {
    std::puts("// Made by \"make symbols\" from the headers of X11, the data of libxkbcommon and the file\n"
              "// Compose of libX11 for en_US.UTF-8.\n#pragma once\n#include <cstdint>\n#include <string_view>\n\nnamespace gesso::window {\n");

    std::map<std::string, xkb_keysym_t> names; // sorted
    std::ifstream header(argv[1]);
    for (std::string line; std::getline(header, line);) {
        if (!line.starts_with("#define XK_")) continue;
        std::string name = line.substr(11, line.find_first_of(" \t", 11) - 11);
        if (xkb_keysym_t s = xkb_keysym_from_name(name.c_str(), XKB_KEYSYM_NO_FLAGS)) names[name] = s;
    }
    std::puts("struct SymbolName {\n    std::string_view name;\n    std::uint32_t symbol;\n    char32_t character; // 0 if none\n};\n"
              "constexpr SymbolName symbol_names[] = {");
    for (const auto &[name, s] : names) {
        std::uint32_t c = xkb_keysym_to_utf32(s);
        std::printf("    {\"%s\", 0x%x, 0x%x},\n", name.c_str(), s, c < 0x20 || c == 0x7f ? 0 : c);
    }

    std::puts("};\n\n// Letters whose upper case is that far away.\nstruct UpperRange {\n    char32_t first, last, step;\n    int difference;\n};\n"
              "constexpr UpperRange upper_ranges[] = {");
    struct Range { char32_t first, last, step; int difference; } r = {};
    auto print = [&] { if (r.first) std::printf("    {0x%x, 0x%x, %u, %d},\n", r.first, r.last, r.step, r.difference); };
    for (char32_t c = 0x61; c < 0x20000; c++) {
        std::uint32_t u = xkb_keysym_to_utf32(xkb_keysym_to_upper(xkb_utf32_to_keysym(c)));
        if (u == 0 || u == c) continue;
        int difference = static_cast<int>(u) - static_cast<int>(c);
        char32_t step = c - r.last;
        if (r.first && difference == r.difference && step <= 2 && (r.first == r.last || step == r.step)) r.step = step, r.last = c;
        else print(), r = {c, c, 1, difference};
    }
    print();

    std::puts("};\n\n// Capitals that are not the upper case of any letter.\nconstexpr char32_t other_capitals[] = {");
    std::set<std::uint32_t> uppers;
    for (std::uint32_t c = 0x41; c < 0x20000; c++)
        if (std::uint32_t u = xkb_keysym_to_utf32(xkb_keysym_to_upper(xkb_utf32_to_keysym(c))); u != c) uppers.insert(u);
    for (std::uint32_t c = 0x41; c < 0x20000; c++) {
        xkb_keysym_t s = xkb_utf32_to_keysym(c);
        if (xkb_keysym_to_lower(s) != s && !uppers.contains(c)) std::printf("    0x%x,\n", c);
    }

    std::puts("};\n\n// Lines of keys and the text for them. Key 0xSSNN without a character is U+E0NN.\n"
              "constexpr std::string_view compositions = R\"compose(");
    xkb_context *context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    std::FILE *file = std::fopen(argv[2], "r");
    xkb_compose_table *table = xkb_compose_table_new_from_file(context, file, "en_US.UTF-8", XKB_COMPOSE_FORMAT_TEXT_V1, XKB_COMPOSE_COMPILE_NO_FLAGS);
    xkb_compose_table_iterator *i = xkb_compose_table_iterator_new(table);
    std::map<std::string, std::string> lines;
    while (xkb_compose_table_entry *e = xkb_compose_table_iterator_next(i)) {
        std::size_t n;
        const xkb_keysym_t *s = xkb_compose_table_entry_sequence(e, &n);
        std::string keys;
        bool usable = true;
        for (std::size_t k = 0; k < n; k++) {
            std::uint32_t c = xkb_keysym_to_utf32(s[k]);
            if (s[k] == XKB_KEY_Multi_key || (s[k] >= 0xfe50 && s[k] < 0xfea6)) c = 0xe000 | (s[k] & 0xff);
            else if (s[k] >= 0xff80 && s[k] <= 0xffbd) usable = false; // the keypad types what other keys do
            if (s[k] == XKB_KEY_approximate) usable = false; // is another name for U+223C, which has the same sequences
            if (c < 0x20) usable = false;
            keys += utf8(c);
        }
        if (usable) lines[keys] = xkb_compose_table_entry_utf8(e);
    }
    for (const auto &[keys, text] : lines) std::printf("%s\t%s\n", keys.c_str(), text.c_str());
    std::puts(")compose\";\n\n} // namespace gesso::window");
    std::fprintf(stderr, "%zu names, %zu sequences\n", names.size(), lines.size());
}

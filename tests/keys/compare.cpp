// Compares keyboards with libxkbcommon: every key of every given layout, such as de or
// de:neo, with all modifiers; and with "compose FILE", what dead keys and Compose type.
#include "window/keymap.h"
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <xkbcommon/xkbcommon-compose.h>
#include <xkbcommon/xkbcommon.h>

using namespace gesso::window;

static int differences = 0;
static long compared = 0;

static bool is_control(const std::string &s) { return s.size() == 1 && (static_cast<unsigned char>(s[0]) < 0x20 || s[0] == 0x7f); }

static void layout(xkb_context *context, const std::string &name) {
    std::size_t colon = name.find(':');
    std::string first = name.substr(0, colon), variant = colon == name.npos ? "" : name.substr(colon + 1);
    std::string both = first + ",us", variants = variant + ","; // with a second group, as many users have it
    xkb_rule_names rules = {"evdev", "pc105", both.c_str(), variants.c_str(), "compose:menu"};
    xkb_keymap *theirs = xkb_keymap_new_from_names(context, &rules, XKB_KEYMAP_COMPILE_NO_FLAGS);
    if (!theirs) return void(std::printf("%s: libxkbcommon refuses it\n", name.c_str()));
    char *text = xkb_keymap_get_as_string(theirs, XKB_KEYMAP_FORMAT_TEXT_V1);
    Keymap ours = Keymap::parse(text);
    xkb_keymap_unref(theirs); // programs only see the text, which lacks a few details
    theirs = xkb_keymap_new_from_string(context, text, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
    std::free(text);
    xkb_state *state = xkb_state_new(theirs);
    int wrong = 0;
    for (xkb_keycode_t key = xkb_keymap_min_keycode(theirs); key <= xkb_keymap_max_keycode(theirs); key++) {
        if (!xkb_keymap_num_layouts_for_key(theirs, key)) continue;
        const xkb_keysym_t *symbols; // without any, it does not matter
        if (!xkb_keymap_key_get_syms_by_level(theirs, key, 0, 0, &symbols)) continue;
        if (ours.repeats(key) != static_cast<bool>(xkb_keymap_key_repeats(theirs, key)))
            if (wrong++ < 5) std::printf("%s: key %u repeats differently\n", name.c_str(), key);
    }
    for (std::uint32_t group = 0; group < 3; group++)
        for (std::uint32_t mods = 0; mods < 256; mods++) {
            xkb_state_update_mask(state, mods, 0, 0, 0, 0, group);
            for (xkb_keycode_t key = xkb_keymap_min_keycode(theirs); key <= xkb_keymap_max_keycode(theirs); key++) {
                if (!xkb_keymap_num_layouts_for_key(theirs, key)) continue;
                compared++;
                xkb_keysym_t want = xkb_state_key_get_one_sym(state, key);
                if (want >= 0x1000000 && want < 0x1000100) continue; // a mistake in two layouts, treated as other symbols
                Symbol got = ours.symbol(key, mods, group);
                char32_t c = character(got);
                std::string typed = c ? utf8(c) : "";
                char expected[64] = "";
                xkb_keysym_to_utf8(want, expected, sizeof expected);
                if (is_control(expected)) expected[0] = 0;
                if (typed == expected && (*expected || got == want || symbol_named("NoSymbol") == got)) continue;
                char symbol[64];
                xkb_keysym_get_name(want, symbol, sizeof symbol);
                if (wrong++ < 5) std::printf("%s: key %u, modifiers %x, group %u: 0x%x '%s' instead of %s '%s'\n", name.c_str(), key, mods, group, got, typed.c_str(), symbol, expected);
            }
        }
    differences += wrong != 0;
    xkb_state_unref(state);
    xkb_keymap_unref(theirs);
}

static void compose(xkb_context *context, const char *path) {
    std::FILE *file = std::fopen(path, "r");
    xkb_compose_table *table = file ? xkb_compose_table_new_from_file(context, file, "en_US.UTF-8", XKB_COMPOSE_FORMAT_TEXT_V1, XKB_COMPOSE_COMPILE_NO_FLAGS) : nullptr;
    if (!table) { std::printf("cannot read %s\n", path); differences++; return; }
    std::fclose(file);
    xkb_compose_state *theirs = xkb_compose_state_new(table, XKB_COMPOSE_STATE_NO_FLAGS);
    Composer ours;
    std::vector<xkb_keysym_t> all;
    auto type = [&](xkb_keysym_t s) {
        xkb_compose_state_feed(theirs, s);
        char expected[256] = "";
        xkb_compose_status status = xkb_compose_state_get_status(theirs);
        if (status == XKB_COMPOSE_COMPOSED) xkb_compose_state_get_utf8(theirs, expected, sizeof expected);
        else if (status == XKB_COMPOSE_NOTHING) xkb_keysym_to_utf8(s, expected, sizeof expected);
        std::string got = ours.add(s);
        compared++;
        if (got != expected && differences++ < 20) std::printf("after 0x%x: '%s' instead of '%s'\n", s, got.c_str(), expected);
    };
    xkb_compose_table_iterator *i = xkb_compose_table_iterator_new(table);
    while (xkb_compose_table_entry *e = xkb_compose_table_iterator_next(i)) {
        std::size_t n;
        const xkb_keysym_t *s = xkb_compose_table_entry_sequence(e, &n);
        // Here, symbols for the same character count as one: the digits of the keypad, and this one.
        bool usable = true;
        for (std::size_t k = 0; k < n; k++) usable = usable && !(s[k] >= 0xff80 && s[k] <= 0xffbd) && s[k] != XKB_KEY_approximate;
        if (!usable) continue;
        for (std::size_t k = 0; k < n; k++) type(s[k]), all.push_back(s[k]);
    }
    std::mt19937 random(1); // mostly sequences that do not exist
    for (int k = 0; k < 20000; k++) type(all[random() % all.size()]);
    xkb_compose_table_iterator_free(i);
    xkb_compose_state_unref(theirs);
    xkb_compose_table_unref(table);
}

int main(int argc, char **argv) {
    xkb_context *context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    xkb_context_set_log_level(context, XKB_LOG_LEVEL_CRITICAL);
    if (argc == 3 && !std::strcmp(argv[1], "compose")) compose(context, argv[2]);
    else for (int i = 1; i < argc; i++) layout(context, argv[i]);
    xkb_context_unref(context);
    std::printf("%s and so on: %ld compared, %d differ\n", argv[1], compared, differences);
    return differences != 0;
}

// Keyboard layouts on Linux. "make test-keys" compares all that there are with libxkbcommon,
// and "make test-window" types.
#ifdef __linux__
#include "test.h"
#include "window/keymap.h"
#include <random>

using namespace gesso::window;

static const std::string layout = R"(xkb_keymap { // a comment
xkb_keycodes "some" { minimum = 8; <A> = 38; <E> = 26; <1> = 10; <SHFT> = 50; <ALT> = 108; <LOCK> = 66; alias <AA> = <A>; };
xkb_types "some" {
    virtual_modifiers LevelThree, Nothing;
    type "ONE_LEVEL" { modifiers= none; };
    type "TWO_LEVEL" { modifiers= Shift; map[Shift]= 2; level_name[1]= "a; }"; };
    type "ALPHABETIC" { modifiers= Shift+Lock; map[Shift]= Level2; map[Lock]= 2; };
    type "THREE" { modifiers= Shift+LevelThree+Nothing; map[Shift]= 2; map[LevelThree]= 3; map[Nothing]= 2; };
};
xkb_compatibility "some" {
    interpret ISO_Level3_Shift+AnyOf(all) { virtualModifier= LevelThree; action= SetMods(modifiers=LevelThree); };
};
xkb_symbols "some" {
    name[1]="Some";
    key <AA> { [ a, A ], [ Cyrillic_ef, Cyrillic_EF ] };
    key <E> { type[1]= "THREE", symbols[1]= [ e, E, EuroSign ], actions[1]= [ NoAction(), NoAction() ] };
    key <1> { [ eacute, 1 ] };
    key <SHFT> { [ Shift_L ] };
    key <ALT> { repeat= No, [ ISO_Level3_Shift ] };
    modifier_map Shift { <SHFT> };
    modifier_map Mod5 { <ALT> };
};
};)";

TEST(keyboard_layouts) {
    Keymap map = Keymap::parse(layout);
    auto typed = [&](std::size_t key, std::uint32_t mods, std::uint32_t group = 0) {
        char32_t c = character(map.typed(key, mods, group));
        return c ? utf8(c) : "";
    };
    const std::uint32_t alt_gr = 128, num_lock = 16;
    CHECK_EQ(typed(38, 0), "a");
    CHECK_EQ(typed(38, mod_shift | num_lock), "A");
    CHECK_EQ(typed(38, mod_lock), "A");
    CHECK_EQ(typed(38, mod_lock | mod_shift), "a");
    CHECK_EQ(typed(38, mod_shift, 1), "Ф");
    CHECK_EQ(typed(38, 0, 2), "a"); // there are only two groups
    CHECK_EQ(typed(26, alt_gr), "€");
    CHECK_EQ(typed(26, mod_lock), "E"); // although the type of this key knows nothing of Caps Lock
    CHECK_EQ(typed(10, mod_shift), "1");
    CHECK_EQ(typed(10, mod_lock), "É");
    for (std::uint32_t mod : {mod_control, mod_alt, mod_meta}) CHECK_EQ(typed(38, mod), "");
    CHECK_EQ(typed(50, 0), "");
    CHECK_EQ(typed(11, 0) + typed(100000, 0), "");
    CHECK_EQ(map.shortcut(38, 0), U'a');
    CHECK_EQ(map.shortcut(38, 1), U'a'); // the second group is Russian, so this takes the first
    CHECK_EQ(map.shortcut(10, 0), U'é');
    CHECK_EQ(map.shortcut(50, 0), 0u);
    CHECK_EQ(Keymap().shortcut(38, 0), U'a'); // as on a US keyboard
    CHECK_EQ(Keymap().shortcut(61, 0), U'/');
    CHECK_EQ(Keymap().shortcut(65, 0), U' ');
    for (std::size_t key : {0, 9, 22, 23, 36, 37, 50, 62, 64, 66, 111, 100000}) CHECK_EQ(Keymap().shortcut(key, 0), 0u);
    CHECK(map.repeats(38) && !map.repeats(50) && !map.repeats(108) && !map.repeats(100000));
}

TEST(dead_keys_and_compose) {
    Composer composer;
    auto type = [&](std::initializer_list<const char *> names) {
        std::string s;
        for (const char *name : names) s += composer.add(symbol_named(name));
        return s;
    };
    CHECK_EQ(type({"a", "udiaeresis", "U20AC"}), "aü€");
    CHECK_EQ(type({"dead_circumflex", "e", "e"}), "êe");
    CHECK_EQ(type({"dead_circumflex", "Shift_L", "E"}), "Ê");
    CHECK_EQ(type({"dead_acute", "space"}), "'");
    CHECK_EQ(type({"dead_circumflex", "dead_acute", "a"}), "ấ");
    CHECK_EQ(type({"Multi_key", "s", "s"}), "ß");
    CHECK_EQ(type({"Multi_key", "minus", "greater", "x"}), "→x");
    CHECK_EQ(type({"dead_acute", "x", "x"}), "x"); // what does not exist is dropped
    CHECK_EQ(type({"dead_acute", "BackSpace", "a"}), "a");
    type({"dead_acute"});
    composer.reset();
    CHECK_EQ(type({"a"}), "a");
}

// With the sanitizers of "make test-gcc", this finds reads outside the data.
TEST(damaged_layouts_do_no_harm) {
    std::mt19937 random(1);
    std::size_t sum = 0;
    auto use = [&](const Keymap &map) {
        for (std::size_t key = 0; key < 120; key++) sum += map.typed(key, random() & 255, random() & 3) + map.repeats(key);
    };
    for (std::size_t n = 0; n < layout.size(); n++) use(Keymap::parse(std::string_view(layout).substr(0, n)));
    for (int i = 0; i < 2000; i++) {
        std::string bad = layout;
        for (unsigned k = 0; k <= i % 8u; k++) {
            std::size_t at = random() % bad.size();
            if (k % 2) bad.erase(at, random() % 20);
            else bad[at] = "{}[]()<>;,=+\"\0 1"[random() % 16];
        }
        use(Keymap::parse(bad));
        std::vector<std::uint8_t> answer(random() % 400);
        for (std::uint8_t &b : answer) b = static_cast<std::uint8_t>(random() % 3 ? random() % 6 : random());
        use(Keymap::read(answer.data(), answer.size()));
    }
    CHECK(sum > 0);
}
#endif

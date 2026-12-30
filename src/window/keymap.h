// What keys mean on Linux, where the display server only tells which key was pressed, and
// what the layout of the keyboard is.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gesso::window {

// What a key types on a US keyboard, without Shift, by its number on Linux; 0 if nothing.
constexpr char32_t us_character(std::size_t key) {
    constexpr char characters[] = "\0\0" "1234567890-=\0\0qwertyuiop[]\0\0asdfghjkl;'`\0\\zxcvbnm,./\0\0\0 ";
    return key < sizeof characters ? static_cast<char32_t>(characters[key]) : 0;
}

// Symbols are numbered as in X11: letters, but also dead accents and keys like Shift.
using Symbol = std::uint32_t;

// Modifiers are bits: Shift, Lock (Caps Lock), Control, and five or more whose meaning
// depends on the layout, though the first is always Alt and the fourth the Windows key.
constexpr std::uint32_t mod_shift = 1, mod_lock = 2, mod_control = 4, mod_alt = 8, mod_meta = 64;

struct Keymap {
    // Which level of a key some modifiers pick. The first level is for all others.
    struct Type {
        struct Entry {
            std::uint32_t mods, preserved; // the latter still have their effect on the symbol
            std::size_t level;
        };
        std::uint32_t mods = 0; // the only ones that matter
        std::vector<Entry> entries;
    };
    struct Group { // one of several layouts between which the user switches
        std::size_t type = 0;
        std::vector<Symbol> levels;
    };
    struct Key {
        std::vector<Group> groups;
        enum { wrap, clamp, redirect } missing = wrap; // what happens for groups that the key lacks
        std::size_t target = 0;                        // of redirect
        bool repeats = true;
    };
    std::vector<Type> types;
    std::vector<Key> keys; // by the numbers of X11, which are 8 above those of Linux

    // The text format, as Wayland sends it. What it does not understand, it leaves out.
    static Keymap parse(std::string_view text);
    // The answer of X11 to GetMap, with types and symbols.
    static Keymap read(const std::uint8_t *data, std::size_t size);

    // 0 if there is none.
    Symbol symbol(std::size_t key, std::uint32_t mods, std::uint32_t group) const;
    // The same, but only what is to be typed: nothing for shortcuts such as Ctrl+C.
    Symbol typed(std::size_t key, std::uint32_t mods, std::uint32_t group) const;
    // For Event::shortcut: what the key types without modifiers. If the group has no Latin
    // letters, this takes another one that has them, and a US keyboard if there is none.
    char32_t shortcut(std::size_t key, std::uint32_t group) const;
    bool repeats(std::size_t key) const;

private:
    bool has_latin(std::uint32_t group) const;
    Symbol find(std::size_t key, std::uint32_t mods, std::uint32_t group, std::uint32_t &consumed) const;
};

Symbol symbol_named(std::string_view name); // 0 if unknown
char32_t character(Symbol symbol);          // 0 if it has none that can be typed
char32_t upper(char32_t c);
std::string utf8(char32_t c);

// Dead keys and the Compose key: turns several symbols into one text.
class Composer {
public:
    std::string add(Symbol symbol); // what to type now, if anything
    void reset() { pending_.clear(); }

private:
    std::string pending_; // as the table in symbols.h writes them
};

} // namespace gesso::window

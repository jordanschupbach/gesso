#ifdef __linux__
#include "window/keymap.h"
#include "window/symbols.h"
#include <algorithm>
#include <charconv>
#include <cstring>
#include <iterator>
#include <map>

namespace gesso::window {

// Symbols.

Symbol symbol_named(std::string_view name) {
    auto hex = [&](std::size_t start) {
        Symbol v = 0;
        auto [end, error] = std::from_chars(name.data() + start, name.data() + name.size(), v, 16);
        return error == std::errc() && end == name.data() + name.size() ? v : 0;
    };
    if (name.size() == 1 && name[0] >= '0' && name[0] <= '9') return static_cast<Symbol>(name[0]);
    if (name.starts_with("0x")) return hex(2);
    auto found = std::lower_bound(std::begin(symbol_names), std::end(symbol_names), name,
                                  [](const SymbolName &s, std::string_view n) { return s.name < n; });
    if (found != std::end(symbol_names) && found->name == name) return found->symbol;
    if (name.size() >= 5 && name[0] == 'U')
        if (Symbol c = hex(1)) return c < 0x100 ? c : 0x1000000 | c;
    return 0;
}

char32_t character(Symbol s) {
    if ((s >= 0x20 && s < 0x7f) || (s >= 0xa0 && s < 0x100)) return s;
    if (s >= 0x1000000 && s <= 0x110ffff) return s < 0x1000020 || (s >= 0x100007f && s < 0x10000a0) ? 0 : s - 0x1000000;
    if (s == 0xff80 || (s >= 0xffaa && s <= 0xffb9) || s == 0xffbd) return s & 0x7f; // the keypad
    if (s >= 0x10081200 && s <= 0x1008120b) return static_cast<unsigned char>("0123456789*#"[s - 0x10081200]); // of phones
    for (const SymbolName &n : symbol_names)
        if (n.symbol == s) return n.character;
    return 0;
}

char32_t upper(char32_t c) {
    for (const UpperRange &r : upper_ranges)
        if (c >= r.first && c <= r.last && (c - r.first) % r.step == 0) return c + static_cast<char32_t>(r.difference);
    return c;
}

std::string utf8(char32_t c) {
    std::string s;
    if (c < 0x80) return {static_cast<char>(c)};
    int more = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
    constexpr int start[] = {0, 0xc0, 0xe0, 0xf0};
    s += static_cast<char>(start[more] | static_cast<int>(c >> 6 * more));
    while (more-- > 0) s += static_cast<char>(0x80 | (c >> 6 * more & 63));
    return s;
}

static bool is_keypad(Symbol s) { return s >= 0xff80 && s <= 0xffbd; }
static bool is_modifier(Symbol s) {
    return (s >= 0xffe1 && s <= 0xffee) || (s >= 0xfe01 && s <= 0xfe13) || s == 0xff7e || s == 0xff7f;
}
static bool is_small(char32_t c) {
    // Some have no capitals, most of which are raised or lowered.
    constexpr struct { char32_t first, last; } others[] = {{0xaa, 0xaa}, {0xba, 0xba}, {0x2b0, 0x2b8}, {0x2c0, 0x2c1}, {0x2e0, 0x2e4},
        {0x10fc, 0x10fc}, {0x1d2c, 0x1d6a}, {0x1d78, 0x1d78}, {0x1d9b, 0x1dbf}, {0x2071, 0x2071}, {0x207f, 0x207f}, {0x2090, 0x209c}};
    return upper(c) != c || std::any_of(std::begin(others), std::end(others), [&](const auto &r) { return c >= r.first && c <= r.last; });
}
static bool is_capital(char32_t c) {
    return std::find(std::begin(other_capitals), std::end(other_capitals), c) != std::end(other_capitals) ||
           std::any_of(std::begin(upper_ranges), std::end(upper_ranges), [&](const UpperRange &r) {
               char32_t from = c - static_cast<char32_t>(r.difference);
               return from >= r.first && from <= r.last && (from - r.first) % r.step == 0;
           });
}
static bool is_pair(Symbol small, Symbol large) { return is_small(character(small)) && is_capital(character(large)); }

// Keymaps.

Symbol Keymap::find(std::size_t key, std::uint32_t mods, std::uint32_t group, std::uint32_t &consumed) const {
    consumed = 0;
    if (key >= keys.size() || keys[key].groups.empty()) return 0;
    const Key &k = keys[key];
    std::size_t g = group;
    if (g >= k.groups.size()) {
        if (k.missing == Key::wrap) g %= k.groups.size();
        else if (k.missing == Key::clamp) g = k.groups.size() - 1;
        else g = k.target < k.groups.size() ? k.target : 0;
    }
    std::size_t level = 0;
    if (k.groups[g].type < types.size()) {
        const Type &type = types[k.groups[g].type];
        consumed = type.mods;
        for (const Type::Entry &e : type.entries)
            if (e.mods == (mods & type.mods)) {
                level = e.level;
                consumed &= ~e.preserved;
                break;
            }
    }
    return level < k.groups[g].levels.size() ? k.groups[g].levels[level] : 0;
}

Symbol Keymap::symbol(std::size_t key, std::uint32_t mods, std::uint32_t group) const {
    std::uint32_t consumed;
    Symbol s = find(key, mods, group, consumed);
    if (!(mods & mod_lock & ~consumed)) return s;
    // The type knows nothing of Caps Lock, which then only works on letters.
    char32_t c = character(s), u = upper(c);
    return u == c ? s : u < 0x100 ? u : 0x1000000 | u;
}

Symbol Keymap::typed(std::size_t key, std::uint32_t mods, std::uint32_t group) const {
    std::uint32_t consumed;
    find(key, mods, group, consumed);
    if (mods & ~consumed & (mod_control | mod_alt | mod_meta)) return 0;
    return symbol(key, mods, group);
}

bool Keymap::has_latin(std::uint32_t group) const {
    for (std::size_t key = 0; key < keys.size(); key++)
        if (symbol(key, 0, group) == 'a') return true;
    return false;
}

char32_t Keymap::shortcut(std::size_t key, std::uint32_t group) const {
    std::uint32_t groups = 0;
    for (const Key &k : keys) groups = std::max(groups, static_cast<std::uint32_t>(k.groups.size()));
    for (std::uint32_t other = 0; !has_latin(group); group = other++)
        if (other == groups) return key < 8 ? 0 : us_character(key - 8);
    return character(symbol(key, 0, group));
}

bool Keymap::repeats(std::size_t key) const { return key < keys.size() && keys[key].repeats; }

// The text format: sections in braces, made of statements like
//     key <AD03> { type[1]= "FOUR_LEVEL", symbols[1]= [ e, E, EuroSign, cent ] };

namespace {

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) { next(); }

    Keymap run() {
        while (!token_.empty()) {
            std::string_view section = token_;
            next();
            if (section == "xkb_keymap" || section == "}" || section == ";" || section == "{") continue;
            while (!token_.empty() && token_ != "{") next(); // its name
            next();
            while (!token_.empty() && token_ != "}") {
                if (section == "xkb_keycodes") keycode();
                else if (section == "xkb_types") type();
                else if (section == "xkb_compatibility" || section == "xkb_compat") interpretation();
                else if (section == "xkb_symbols") key();
                skip(";");
                next();
            }
            next();
        }
        return finish();
    }

private:
    struct Mods { // by name, since what they are is only known at the end
        std::uint32_t real = 0;
        std::vector<std::string_view> named;
    };
    struct Entry {
        Mods mods, preserved;
        std::size_t level = 0;
    };
    struct Type {
        Mods mods;
        std::vector<Entry> entries;
        Entry &entry(const Mods &m) {
            for (Entry &e : entries)
                if (e.mods.real == m.real && e.mods.named == m.named) return e;
            entries.push_back({m, {}, 0});
            return entries.back();
        }
    };
    struct Interpretation {
        Symbol symbol;
        std::string_view mod;
        bool first_level = false, repeats = false, any_key = false; // the latter also without a modifier
    };

    // Tokens: names and numbers, <KEY>, "text" without the quotes, or a single character.
    void next() {
        for (;;) {
            while (at_ < text_.size() && (static_cast<unsigned char>(text_[at_]) <= ' ')) at_++;
            if (at_ < text_.size() && (text_[at_] == '#' || text_.substr(at_, 2) == "//")) at_ = std::min(text_.find('\n', at_), text_.size());
            else break;
        }
        std::size_t start = at_;
        quoted_ = false;
        if (at_ == text_.size()) return void(token_ = {});
        char c = text_[at_++];
        auto is_word = [](char d) { return (d >= '0' && d <= '9') || ((d | 32) >= 'a' && (d | 32) <= 'z') || d == '_'; };
        if (c == '"') {
            std::size_t end = std::min(text_.find('"', at_), text_.size());
            token_ = text_.substr(at_, end - at_);
            at_ = std::min(end + 1, text_.size());
            quoted_ = true;
            if (token_.empty()) token_ = "\""; // an empty token is the end
            return;
        }
        if (c == '<') at_ = std::min(text_.find('>', at_), text_.size() - 1) + 1;
        else if (is_word(c))
            while (at_ < text_.size() && is_word(text_[at_])) at_++;
        token_ = text_.substr(start, at_ - start);
    }
    char first() const { return token_.empty() ? '\0' : token_[0]; }
    bool is(std::string_view what) const { return !quoted_ && token_ == what; }
    bool accept(std::string_view what) {
        if (!is(what)) return false;
        next();
        return true;
    }
    // To the next of these characters that is not in inner brackets, or the end of those around.
    void skip(std::string_view ends) {
        for (int depth = 0; !token_.empty(); next()) {
            if (quoted_ || token_.size() != 1) continue;
            char c = token_[0];
            if (depth == 0 && (ends.find(c) != ends.npos)) return;
            if (c == '{' || c == '[' || c == '(') depth++;
            else if ((c == '}' || c == ']' || c == ')') && --depth < 0) return;
        }
    }
    std::string_view take() {
        std::string_view t = token_;
        next();
        return t;
    }
    static std::uint32_t number(std::string_view s) {
        std::uint32_t v = 0;
        bool hex = s.starts_with("0x");
        std::from_chars(s.data() + (hex ? 2 : 0), s.data() + s.size(), v, hex ? 16 : 10);
        return v;
    }
    // [1], [Group1], [Level1]: counted from 0
    static std::size_t position(std::string_view s) {
        while (!s.empty() && (s[0] < '0' || s[0] > '9')) s.remove_prefix(1);
        std::uint32_t n = number(s);
        return n > 0 && n <= 64 ? n - 1 : 0;
    }
    Mods mods() {
        Mods m;
        do {
            if (std::uint32_t bit = real_mod(token_)) m.real |= bit;
            else if (first() >= '0' && first() <= '9') m.real |= number(token_);
            else if (!is("none") && !is("None")) m.named.push_back(token_);
            next();
        } while (accept("+") && !token_.empty());
        return m;
    }
    static std::uint32_t real_mod(std::string_view name) {
        constexpr std::string_view names[] = {"Shift", "Lock", "Control", "Mod1", "Mod2", "Mod3", "Mod4", "Mod5"};
        for (std::uint32_t i = 0; i < 8; i++)
            if (names[i] == name) return 1u << i;
        return 0;
    }

    void keycode() { // <AE01> = 10;  or  alias <MENU> = <COMP>;
        bool alias = accept("alias");
        if (first() != '<') return;
        std::string_view name = take();
        if (!accept("=")) return;
        if (alias) {
            if (auto found = codes_.find(token_); found != codes_.end()) codes_[name] = found->second;
        } else if (std::uint32_t code = number(token_); code < 768) codes_[name] = code;
    }

    void type() {
        if (accept("virtual_modifiers")) return virtual_modifiers();
        if (!accept("type")) return;
        Type type;
        std::string_view name = take();
        if (!accept("{")) return;
        while (!token_.empty() && !is("}")) {
            std::string_view what = take();
            if (what == "modifiers") {
                accept("=");
                type.mods = mods();
            } else if ((what == "map" || what == "preserve") && accept("[")) {
                Entry &entry = type.entry(mods());
                accept("]"), accept("=");
                if (what == "map") entry.level = position(token_);
                else entry.preserved = mods();
            }
            skip(";");
            accept(";");
        }
        next();
        type_numbers_[name] = types_.size();
        types_.push_back(type);
    }

    void virtual_modifiers() { // NumLock, Alt, Hyper=0x4000
        while (!token_.empty() && !is(";")) {
            std::string_view name = take();
            if (accept("=")) virtual_[name] |= mods().real;
            if (!accept(",")) return;
        }
    }

    void interpretation() { // interpret Num_Lock+AnyOf(all) { virtualModifier= NumLock; ... };
        if (accept("virtual_modifiers")) return virtual_modifiers();
        if (!accept("interpret") || is(".")) return;
        Interpretation i{symbol_named(token_), {}}; // 0 for Any
        next();
        if (accept("+")) i.any_key = is("AnyOfOrNone") || is("NoneOf");
        else i.any_key = true;
        skip("{;");
        if (!accept("{")) return;
        while (!token_.empty() && !is("}")) {
            std::string_view what = take();
            accept("=");
            if (what == "virtualModifier") i.mod = token_;
            else if (what == "useModMapMods" || what == "usemodmapmods") i.first_level = is("level1") || is("levelone");
            else if (what == "repeat") i.repeats = is("True") || is("true") || is("Yes") || is("yes");
            skip(";");
            accept(";");
        }
        next();
        if (i.symbol) interpretations_.push_back(i);
    }

    void key() {
        if (accept("modifier_map")) { // Shift { <LFSH>, <RTSH> };
            std::uint32_t mod = real_mod(take());
            if (!accept("{")) return;
            while (!token_.empty() && !is("}")) {
                if (first() == '<') key_mods_[token_] |= mod;
                next();
            }
            return next();
        }
        if (accept("virtual_modifiers")) return virtual_modifiers();
        if (!accept("key")) return;
        auto code = codes_.find(take());
        if (!accept("{") || code == codes_.end()) return;
        if (keymap_.keys.size() <= code->second) keymap_.keys.resize(code->second + 1);
        Keymap::Key &k = keymap_.keys[code->second];
        std::vector<std::string_view> types;
        std::string_view all_types;
        std::size_t next_group = 0;
        while (!token_.empty() && !is("}")) {
            std::size_t group = next_group;
            std::string_view what = "symbols";
            if (!is("[")) {
                what = take();
                if (accept("[")) {
                    group = position(token_);
                    skip("]");
                    accept("]");
                } else if (what == "type") group = 64;
                accept("=");
            }
            if (what == "symbols" && accept("[")) {
                if (k.groups.size() <= group) k.groups.resize(group + 1);
                next_group = group + 1;
                k.groups[group].levels = symbols();
            } else if (what == "type") {
                if (group == 64) all_types = token_;
                else {
                    if (types.size() <= group) types.resize(group + 1);
                    types[group] = token_;
                }
            } else if (what == "repeat") repeats_[code->second] = !(is("No") || is("False") || is("no") || is("false"));
            else if (what == "virtualMods" || what == "vmods") for (std::string_view m : mods().named) key_named_[code->second].push_back(m);
            else if (what == "groupsClamp") k.missing = Keymap::Key::clamp;
            else if (what == "groupsRedirect") k.missing = Keymap::Key::redirect, k.target = position(token_);
            skip(",");
            accept(",");
        }
        next();
        for (std::size_t g = 0; g < k.groups.size(); g++) {
            std::string_view name = g < types.size() && !types[g].empty() ? types[g] : all_types;
            if (name.empty()) name = usual_type(k.groups[g].levels);
            auto found = type_numbers_.find(name);
            k.groups[g].type = found == type_numbers_.end() ? types_.size() : found->second;
        }
    }

    // [ a, A, {x, y} ]: several symbols on one level are rare, and only the first counts.
    std::vector<Symbol> symbols() {
        std::vector<Symbol> levels;
        while (!token_.empty() && !is("]") && levels.size() < 64) {
            accept("{");
            levels.push_back(symbol_named(token_));
            skip(",");
            accept("}");
            skip(",");
            accept(",");
        }
        accept("]");
        return levels;
    }

    // The type of a key that does not tell.
    static std::string_view usual_type(const std::vector<Symbol> &s) {
        if (s.size() < 2) return "ONE_LEVEL";
        bool letter = is_pair(s[0], s[1]), keypad = is_keypad(s[0]) || is_keypad(s[1]);
        if (s.size() == 2) return letter ? "ALPHABETIC" : keypad ? "KEYPAD" : "TWO_LEVEL";
        if (letter) return s.size() > 3 && is_pair(s[2], s[3]) ? "FOUR_LEVEL_ALPHABETIC" : "FOUR_LEVEL_SEMIALPHABETIC";
        return keypad ? "FOUR_LEVEL_KEYPAD" : "FOUR_LEVEL";
    }

    Keymap finish() {
        // Named modifiers are those real ones that belong to the keys with certain symbols.
        for (const auto &[name, mods] : key_mods_) {
            auto code = codes_.find(name);
            if (code == codes_.end() || code->second >= keymap_.keys.size()) continue;
            const Keymap::Key &k = keymap_.keys[code->second];
            for (const Interpretation &i : interpretations_)
                for (std::size_t g = 0; g < k.groups.size(); g++)
                    for (std::size_t l = 0; l < k.groups[g].levels.size(); l++)
                        if (!i.mod.empty() && k.groups[g].levels[l] == i.symbol && !(i.first_level && (g || l))) virtual_[i.mod] |= mods;
            for (std::string_view m : key_named_[code->second]) virtual_[m] |= mods;
            repeats_.insert({code->second, false}); // unless the key itself tells
        }
        // Keys that first of all do something, as Shift and Scroll Lock do, only repeat if that says so.
        for (std::size_t code = 0; code < keymap_.keys.size(); code++) {
            Keymap::Key &k = keymap_.keys[code];
            bool known = false, repeats = false;
            if (!k.groups.empty() && !k.groups[0].levels.empty())
                for (const Interpretation &i : interpretations_)
                    if (i.symbol == k.groups[0].levels[0] && i.any_key) known = true, repeats |= i.repeats;
            auto told = repeats_.find(code);
            k.repeats = told != repeats_.end() ? told->second : repeats || !known;
        }
        auto resolve = [&](const Mods &m, bool *all = nullptr) {
            std::uint32_t bits = m.real;
            for (std::string_view name : m.named) {
                bits |= virtual_[name];
                if (all && !virtual_[name]) *all = false;
            }
            return bits;
        };
        for (const Type &t : types_) {
            Keymap::Type type{resolve(t.mods), {}};
            for (const Entry &e : t.entries) {
                bool all = true; // else it would be used without the modifiers that it needs
                std::uint32_t bits = resolve(e.mods, &all);
                if (all) type.entries.push_back({bits, resolve(e.preserved), e.level});
            }
            keymap_.types.push_back(std::move(type));
        }
        return std::move(keymap_);
    }

    std::string_view text_, token_;
    std::size_t at_ = 0;
    bool quoted_ = false;
    Keymap keymap_;
    std::map<std::string_view, std::size_t> codes_, type_numbers_;
    std::vector<Type> types_;
    std::vector<Interpretation> interpretations_;
    std::map<std::string_view, std::uint32_t> key_mods_, virtual_;
    std::map<std::size_t, std::vector<std::string_view>> key_named_;
    std::map<std::size_t, bool> repeats_;
};

} // namespace

Keymap Keymap::parse(std::string_view text) { return Parser(text).run(); }

Keymap Keymap::read(const std::uint8_t *data, std::size_t size) {
    std::size_t at = 0;
    auto number = [&](std::size_t bytes) {
        std::uint32_t v = 0;
        if (at + bytes <= size) std::memcpy(&v, data + at, bytes);
        at += bytes;
        return v;
    };
    Keymap map;
    at = 15;
    std::uint32_t types = number(1);
    at = 17;
    std::uint32_t first = number(1);
    at = 20;
    std::uint32_t keys = number(1);
    at = 40;
    for (; types > 0; types--) {
        Type type;
        type.mods = number(1);
        at += 4;
        std::uint32_t entries = number(1), preserve = number(1);
        at += 1;
        std::vector<bool> active;
        for (std::uint32_t i = 0; i < entries; i++) {
            active.push_back(number(1) != 0);
            std::uint32_t mods = number(1);
            type.entries.push_back({mods, 0, number(1)});
            at += 5;
        }
        for (std::uint32_t i = 0; preserve && i < entries; i++) {
            type.entries[i].preserved = number(1);
            at += 3;
        }
        for (std::size_t i = entries; i-- > 0;)
            if (!active[i]) type.entries.erase(type.entries.begin() + static_cast<std::ptrdiff_t>(i));
        map.types.push_back(std::move(type));
    }
    map.keys.resize(first + keys);
    for (std::uint32_t k = first; k < first + keys; k++) {
        std::uint32_t numbers[4];
        for (std::uint32_t &n : numbers) n = number(1);
        std::uint32_t info = number(1), width = number(1), symbols = number(2);
        std::vector<Symbol> all;
        for (; symbols > 0 && at < size; symbols--) all.push_back(number(4));
        Key &key = map.keys[k];
        key.missing = info & 0x40 ? Key::clamp : info & 0x80 ? Key::redirect : Key::wrap;
        key.target = info >> 4 & 3;
        for (std::uint32_t g = 0; g < std::min(info & 15, 4u); g++) {
            auto part = [&](std::size_t n) { return all.begin() + static_cast<std::ptrdiff_t>(std::min(n, all.size())); };
            key.groups.push_back({numbers[g], {part(g * width), part((g + 1) * width)}});
        }
    }
    return map;
}

// Composing.

std::string Composer::add(Symbol s) {
    if (s == 0 || is_modifier(s)) return {};
    char32_t c = character(s);
    // In the table, keys without a character are in a range that Unicode leaves to everyone.
    char32_t key = s == 0xff20 /* Compose */ || (s >= 0xfe50 && s < 0xfea6) ? 0xe000 | (s & 0xff) : c;
    if (key) {
        std::string keys = "\n" + pending_ + utf8(key);
        std::size_t found = compositions.find(keys);
        if (found != compositions.npos) {
            found += keys.size();
            if (compositions[found] == '\t') {
                pending_.clear();
                return std::string(compositions.substr(found + 1, compositions.find('\n', found) - found - 1));
            }
            pending_ = keys.substr(1);
            return {};
        }
    }
    bool failed = !pending_.empty();
    pending_.clear();
    return failed || !c ? "" : utf8(c);
}

} // namespace gesso::window
#endif

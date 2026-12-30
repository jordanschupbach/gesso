// Finding the fonts of the system, by name and by the characters that they have.
#include "find.h"
#include "unicode.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <dirent.h>
#include <fstream>
#include <iterator>
#include <mutex>
#include <set>
#if defined _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace gesso::font {

static std::string environment(const char *name) {
    const char *value = std::getenv(name);
    return value ? value : "";
}

// Calls visit(path) for everything in a folder, in no order.
template <class Visit> static void each_in(const std::string &folder, Visit visit) {
    DIR *d = opendir(folder.c_str());
    if (!d) return;
    while (const dirent *e = readdir(d))
        if (e->d_name[0] != '.') visit(folder + "/" + e->d_name);
    closedir(d);
}

#if !defined _WIN32 && !defined __APPLE__
// The folders that the settings of fontconfig name: <dir>/usr/share/fonts</dir>.
static void add_configured(const std::string &settings, std::vector<std::string> &folders) {
    std::ifstream in(settings, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), {});
    for (std::size_t at = 0; (at = text.find("<dir", at)) != std::string::npos;) {
        std::size_t open = text.find('>', at), end = text.find("</dir>", at);
        if (open == std::string::npos || end == std::string::npos) return;
        std::string options = text.substr(at, open - at), folder = text.substr(open + 1, end - open - 1);
        if (options.find("xdg") != std::string::npos) folder = environment("HOME") + "/.local/share/" + folder;
        else if (folder.starts_with("~")) folder = environment("HOME") + folder.substr(1);
        folders.push_back(folder);
        at = end;
    }
}
#endif

static std::vector<std::string> font_folders() {
    std::vector<std::string> folders;
#if defined _WIN32
    folders = {environment("WINDIR") + "\\Fonts", environment("LOCALAPPDATA") + "\\Microsoft\\Windows\\Fonts"};
#elif defined __APPLE__
    folders = {environment("HOME") + "/Library/Fonts", "/Library/Fonts", "/System/Library/Fonts"};
#else
    std::string own = environment("FONTCONFIG_FILE");
    add_configured(own.empty() ? "/etc/fonts/fonts.conf" : own, folders);
    if (own.empty()) each_in("/etc/fonts/conf.d", [&](const std::string &file) { add_configured(file, folders); });
    if (folders.empty()) folders = {environment("HOME") + "/.local/share/fonts", "/usr/local/share/fonts", "/usr/share/fonts"};
#endif
    return folders;
}

// Reads the parts of a file that say what fonts are in it, which are small.
class Reader {
public:
    explicit Reader(const std::string &file) : in_(file, std::ios::binary) {}
    std::vector<std::uint8_t> read(std::uint64_t at, std::size_t size) {
        std::vector<std::uint8_t> bytes(std::min(size, std::size_t{1} << 20));
        in_.clear();
        in_.seekg(static_cast<std::streamoff>(at));
        in_.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        bytes.resize(static_cast<std::size_t>(std::max(in_.gcount(), std::streamsize{0})));
        return bytes;
    }

private:
    std::ifstream in_;
};

static Bytes view(const std::vector<std::uint8_t> &v) { return {v.data(), v.size()}; }

static std::string lower(std::string s) {
    for (char &c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return s;
}

// The names of a font's family, in lower case.
static std::vector<std::string> read_names(Bytes names) {
    std::vector<std::string> all;
    Bytes text = names.from(static_cast<std::size_t>(names.u16(4)));
    for (std::size_t i = 0, n = static_cast<std::size_t>(names.u16(2)); i < n && i < 2000; i++) {
        Bytes r = names.from(6 + 12 * i); // platform, encoding, language, which name, length, offset
        if ((r.u16(6) != 1 && r.u16(6) != 16) || (r.u16(0) == 1 && r.u16(2) != 0)) continue;
        Bytes s = text.part(static_cast<std::size_t>(r.u16(10)), static_cast<std::size_t>(r.u16(8)));
        std::string name;
        if (r.u16(0) == 1) name.assign(s.data, s.data + s.size);
        else for (std::size_t k = 0; k + 1 < s.size; k += 2) name += s.u16(k) < 128 ? static_cast<char>(s.u16(k)) : '?';
        name = lower(name);
        if (std::find(all.begin(), all.end(), name) == all.end()) all.push_back(name);
    }
    return all;
}

// Adds the font files in a folder and in the folders in it.
static void add_fonts(const std::string &folder, int depth, std::set<std::string> &files) {
    each_in(folder, [&](const std::string &path) {
        std::string kind = path.size() > 4 ? lower(path.substr(path.size() - 4)) : "";
        if (kind == ".ttf" || kind == ".otf" || kind == ".ttc" || kind == ".otc") files.insert(path);
        else if (depth < 8) add_fonts(path, depth + 1, files); // only links can lead deeper: maybe in circles
    });
}

Traits read_traits(Bytes os2, Bytes post, bool color) {
    Traits t;
    if (os2) t.weight = os2.u16(4), t.width = std::clamp(os2.u16(6), 1, 9);
    t.italic = (os2.u16(62) & 0x201) != 0; // or oblique
    t.fixed = post.u32(12) != 0 || (os2.u8(32) == 2 && os2.u8(35) == 9);
    int group = os2.u16(30) >> 8;
    t.serif = os2.u8(32) == 2 && os2.u8(33) > 1 ? os2.u8(33) <= 10 : (group >= 1 && group <= 5) || group == 7;
    t.color = color;
    return t;
}

// Widths have numbers from 1 to 9 in some places, and are parts of the normal one in others.
static constexpr float widths[] = {50, 62.5f, 75, 87.5f, 100, 112.5f, 125, 150, 200};

void Traits::set(const Settings &settings) {
    for (auto [axis, value] : settings) {
        if (axis == tag("wght")) weight = static_cast<int>(value);
        if (axis == tag("ital")) italic = value >= 0.5f;
        if (axis == tag("slnt") && value < -1) italic = true;
        if (axis == tag("wdth"))
            for (int i = 0; i < 9; i++) if (std::fabs(widths[i] - value) < std::fabs(widths[width - 1] - value)) width = i + 1;
    }
}

Traits traits_of(FontStyle style) { return {.weight = style.weight ? style.weight : style.bold ? 700 : 400, .italic = style.italic}; }

Settings settings_for(const Traits &wanted) {
    return {{tag("wght"), static_cast<float>(wanted.weight)}, {tag("wdth"), widths[std::clamp(wanted.width, 1, 9) - 1]},
            {tag("ital"), wanted.italic ? 1.0f : 0.0f}, {tag("slnt"), wanted.italic ? -90.0f : 0.0f}};
}

namespace {

struct Installed {
    Found where;
    std::vector<std::string> names;
    Traits traits;
    std::vector<Axis> axes; // of a variable font
    std::vector<std::pair<char32_t, char32_t>> characters = {}; // ranges, once they are needed

    // What it can look like that is closest to this.
    Traits closest(const Traits &wanted) const {
        Traits t = traits;
        Settings settings;
        for (auto [axis, value] : settings_for(wanted)) for (const Axis &a : axes) if (a.tag == axis) settings.push_back({axis, std::clamp(value, a.least, a.most)});
        t.set(settings);
        return t;
    }
    Found at(const Traits &wanted) const { return {where.file, where.index, axes.empty() ? Settings{} : settings_for(wanted)}; }

    bool has(char32_t c) const {
        auto after = std::upper_bound(characters.begin(), characters.end(), c, [](char32_t x, const auto &range) { return x < range.first; });
        return after != characters.begin() && c <= (after - 1)->second;
    }
};

// Reads tables of a font without the rest of its file.
class Tables {
public:
    Tables(const std::string &file, int index) : reader_(file) {
        std::uint64_t start = 0;
        if (index) start = view(reader_.read(12 + 4 * static_cast<std::uint64_t>(index), 4)).u32(0);
        else if (std::vector<std::uint8_t> head = reader_.read(0, 16); view(head).u32(0) == tag("ttcf")) start = view(head).u32(12);
        directory_ = reader_.read(start, 12 + 16 * 100);
    }
    std::vector<std::uint8_t> operator()(const char *name) {
        Bytes d = record(name);
        return d ? reader_.read(d.u32(8), d.u32(12)) : std::vector<std::uint8_t>{};
    }
    bool has(const char *name) const { return static_cast<bool>(record(name)); }

private:
    Bytes record(const char *name) const {
        Bytes d = view(directory_);
        for (std::size_t i = 0; i < static_cast<std::size_t>(d.u16(4)); i++)
            if (d.u32(12 + 16 * i) == tag(name)) return d.from(12 + 16 * i);
        return {};
    }
    Reader reader_;
    std::vector<std::uint8_t> directory_;
};

} // namespace

static std::vector<Installed> &installed(bool with_characters) {
    static std::vector<Installed> all = [] {
        std::set<std::string> files; // in a fixed order
        for (const std::string &folder : font_folders()) add_fonts(folder, 0, files);
        std::vector<Installed> fonts;
        for (const std::string &file : files)
            for (int index = 0, n = std::min(count(view(Reader(file).read(0, 4096))), 64); index < n; index++) {
                Tables tables(file, index);
                std::vector<std::uint8_t> os2 = tables("OS/2"), post = tables.has("post") ? tables("post") : std::vector<std::uint8_t>{};
                bool color = tables.has("CBDT") || tables.has("COLR") || tables.has("sbix");
                if (!color && !tables.has("glyf") && !tables.has("CFF ") && !tables.has("CFF2")) continue;
                fonts.push_back({{file, index}, read_names(view(tables("name"))), read_traits(view(os2), view(post), color), {}});
                if (tables.has("fvar")) fonts.back().axes = read_axes(view(tables("fvar")));
                Installed &f = fonts.back();
                if (!f.names.empty() && f.names[0].find(" mono") != std::string::npos) f.traits.fixed = true; // some do not say so
            }
        return fonts;
    }();
    static std::once_flag once;
    if (with_characters)
        std::call_once(once, [] {
            for (Installed &f : all) f.characters = CharacterMap(view(Tables(f.where.file, f.where.index)("cmap"))).ranges();
        });
    return all;
}

Found find(const std::string &family, FontStyle style) {
    std::vector<std::string> wanted = {lower(family)};
    if (family.empty()) wanted = {"segoe ui", "helvetica neue", "noto sans", "dejavu sans", "liberation sans", "arial", "freesans"};
    const Traits like = traits_of(style);
    Found best;
    int best_score = 1 << 30;
    for (const Installed &f : installed(false)) {
        int place = 0, places = static_cast<int>(wanted.size());
        while (place < places && std::find(f.names.begin(), f.names.end(), wanted[static_cast<std::size_t>(place)]) == f.names.end()) place++;
        if (place == places) continue;
        const Traits t = f.closest(like);
        int score = place * 100000 + (t.italic != like.italic) * 10000 + std::abs(t.width - like.width) * 1000 + std::abs(t.weight - like.weight);
        if (score >= best_score) continue;
        best_score = score;
        best = f.at(like);
    }
    if (best.file.empty() && family.empty()) // none of these: any other one
        best = find_with(U"Aa0", like, false, [](const Found &) { return true; });
    return best;
}

// Chinese, Japanese and Korean write many of the same characters in slightly different ways.
enum class Han { none, japanese, korean, simplified, traditional };

static Han language_of_user() {
#if defined _WIN32
    int language = GetUserDefaultLangID();
    if ((language & 0x3ff) == 0x12) return Han::korean;
    if ((language & 0x3ff) == 4) return language >> 10 == 2 || language >> 10 == 4 ? Han::simplified : Han::traditional; // China, Singapore
#else
    std::string language;
    for (const char *name : {"LC_ALL", "LC_CTYPE", "LANG"}) if (language.empty()) language = environment(name);
    if (language.starts_with("ko")) return Han::korean;
    if (language.starts_with("zh")) return language.starts_with("zh_TW") || language.starts_with("zh_HK") || language.starts_with("zh_MO") ? Han::traditional : Han::simplified;
#endif
    return Han::japanese; // also what others are used to see
}

static Han language_of(const std::string &name) {
    static const std::pair<const char *, Han> parts[] = {
        {"cjk jp", Han::japanese}, {"cjk kr", Han::korean}, {"cjk sc", Han::simplified}, {"cjk tc", Han::traditional}, {"cjk hk", Han::traditional},
        {"yu gothic", Han::japanese}, {"yu mincho", Han::japanese}, {"meiryo", Han::japanese}, {"ms gothic", Han::japanese}, {"ms mincho", Han::japanese}, {"hiragino", Han::japanese},
        {"malgun", Han::korean}, {"batang", Han::korean}, {"gulim", Han::korean}, {"apple sd gothic", Han::korean}, {"microsoft yahei", Han::simplified}, {"simsun", Han::simplified},
        {"simhei", Han::simplified}, {"pingfang sc", Han::simplified}, {"wenquanyi", Han::simplified}, {"microsoft jhenghei", Han::traditional}, {"mingliu", Han::traditional}, {"pingfang tc", Han::traditional}};
    for (auto [part, language] : parts) if (name.find(part) != name.npos) return language;
    return Han::none;
}

Found find_with(std::u32string_view characters, const Traits &like, bool color, const std::function<bool(const Found &)> &accept) {
    static const Han user = language_of_user();
    bool han = false;
    for (char32_t c : characters) han |= about(c).script == tag("Hani");
    std::vector<std::pair<int, const Installed *>> found;
    for (const Installed &f : installed(true)) {
        if (!std::all_of(characters.begin(), characters.end(), [&](char32_t c) { return f.has(c); })) continue;
        if (color && !f.traits.color) continue;
        const Traits t = f.closest(like);
        int score = std::abs(t.weight - like.weight) / 5 + std::abs(t.width - like.width) * 20 + (t.italic != like.italic) * 60 + (t.serif != like.serif) * 70 +
                    (t.fixed != like.fixed) * 100 + (t.color != color) * 1000;
        if (f.names.empty()) score += 500;
        else {
            const std::string &name = f.names[0];
            // Pixels, or a mere list of the characters that there are.
            if (name.find("unifont") != name.npos || name.find("last resort") != name.npos || name.find("lastresort") != name.npos) score += 5000;
            if (han && language_of(name) != user) score += language_of(name) == Han::none ? 25 : 50;
            for (const char *good : {"noto ", "segoe ", "nirmala ", "dejavu ", "liberation ", "lohit "}) if (name.starts_with(good)) score -= 20;
        }
        found.push_back({score, &f});
    }
    std::stable_sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    for (std::size_t i = 0; i < found.size() && i < 5; i++) {
        const Found where = found[i].second->at(like);
        if (accept(where)) return where;
    }
    return {};
}

} // namespace gesso::font

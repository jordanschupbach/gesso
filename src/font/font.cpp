#include "bidi.h"
#include "face.h"
#include "file.h"
#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <utility>

namespace gesso {

Font::Font(std::vector<std::uint8_t> file, int index)
    : data_(std::make_shared<const Data>(std::make_shared<const std::vector<std::uint8_t>>(std::move(file)), index)) {}

Font Font::load(const std::string &file, int index) {
    std::vector<std::uint8_t> bytes = read_file(file);
    try {
        return Font(std::move(bytes), index);
    } catch (const std::runtime_error &e) {
        throw std::runtime_error(file + ": " + e.what());
    }
}

Font Font::system(const std::string &family, FontStyle style) {
    const char *chosen = std::getenv("GESSO_FONT");
    std::vector<font::Found> files;
    if (family.empty() && chosen)
        for (std::string_view names = chosen; !names.empty();) {
            std::size_t end = std::min(names.find(';'), names.size());
            if (end) files.push_back({std::string(names.substr(0, end)), 0, font::settings_for(font::traits_of(style))});
            names.remove_prefix(std::min(end + 1, names.size()));
        }
    const bool search = files.empty();
    if (search) files.push_back(font::find(family, style));
    if (files[0].file.empty()) throw std::runtime_error(family.empty() ? "found no font on this system" : "there is no font called " + family);
    Font font;
    font.data_ = Data::open(files[0]);
    font.others_ = std::make_shared<Others>();
    for (std::size_t i = 1; i < files.size(); i++) font.others_->faces.push_back({files[i], nullptr});
    font.others_->named = files.size() - 1;
    font.others_->system = search;
    return font;
}

static std::uint32_t tag_of(const std::string &name) {
    std::uint32_t tag = 0;
    for (std::size_t i = 0; i < 4; i++) tag = tag << 8 | (i < name.size() ? static_cast<std::uint8_t>(name[i]) : 0x20u);
    return tag;
}

std::vector<FontAxis> Font::axes() const {
    std::vector<FontAxis> all;
    for (std::size_t i = 0; i < data_->axes.size(); i++) {
        const font::Axis &a = data_->axes[i];
        std::string name;
        for (int shift = 24; shift >= 0; shift -= 8) name += static_cast<char>(a.tag >> shift & 255);
        all.push_back({name, a.least, a.usual, a.most, data_->values[i]});
    }
    return all;
}

Font Font::vary(const std::vector<AxisValue> &values) const {
    font::Settings settings;
    for (std::size_t i = 0; i < data_->axes.size(); i++) settings.push_back({data_->axes[i].tag, data_->values[i]});
    for (const AxisValue &v : values) settings.push_back({tag_of(v.axis), v.value}); // the last one counts
    Font font;
    font.data_ = std::make_shared<const Data>(data_->file, data_->index, settings);
    if (others_) {
        font.others_ = std::make_shared<Others>();
        font.others_->faces.assign(others_->faces.begin(), others_->faces.begin() + static_cast<std::ptrdiff_t>(others_->named));
        font.others_->named = others_->named;
        font.others_->system = others_->system;
    }
    return font;
}

const Font::Data &Font::data(int font) const { return font && others_ ? others_->data(font) : *data_; }

Font::Laid Font::lay_out(std::string_view text, bool to_the_left) const {
    font::Line line(text, to_the_left);
    if (others_) others_->choose(*data_, line);
    std::vector<std::uint8_t> levels;
    for (const font::Line::Run &run : line.runs) levels.push_back(run.level);
    std::vector<font::Placed> out;
    out.reserve(line.letters.size());
    for (std::size_t r : font::visual_order(levels)) {
        const font::Line::Run &run = line.runs[r];
        const Data &d = data(run.font);
        std::size_t start = out.size();
        d.shaper().shape(&line.letters[run.from], run.to - run.from, run.script, run.level & 1, out);
        if (!run.font) continue;
        const double scale = static_cast<double>(data_->units) / static_cast<double>(d.units);
        auto scaled = [&](int v) { return static_cast<int>(std::lround(v * scale)); };
        for (std::size_t i = start; i < out.size(); i++) {
            font::Placed &g = out[i];
            g.x = scaled(g.x), g.y = scaled(g.y), g.advance = scaled(g.advance), g.font = run.font;
        }
    }
    return {std::move(out)};
}

static bool runs_left(std::string_view line, Direction direction) {
    return direction == Direction::right_to_left || (direction == Direction::automatic && direction_of(line) == Direction::right_to_left);
}

Direction direction_of(std::string_view text) {
    std::u32string characters;
    bool maybe = false;
    for (std::size_t at = 0; at < text.size();) {
        characters += font::next_character(text, at);
        maybe |= characters.back() >= 0x590; // before these, none runs to the left
    }
    return maybe && font::runs_left(characters) ? Direction::right_to_left : Direction::left_to_right;
}

// Calls visit(line, number) for each line of a text.
template <class Visit> static void each_line(std::string_view text, Visit visit) {
    for (int number = 0;; number++) {
        std::size_t end = text.find('\n');
        visit(text.substr(0, end), number);
        if (end == text.npos) return;
        text.remove_prefix(end + 1);
    }
}

// Can a line end between a and b, which are not spaces? It can after hyphens in words,
// and around the characters of Chinese and Japanese, but their punctuation stays with
// what it belongs to.
// Thai, Lao, Khmer and Burmese have no spaces between words. Only a dictionary would tell where
// these end, so text is broken there if nothing else helps, and not within what is certainly one
// syllable: is there a new one between a and b, which c follows?
static bool can_split(char32_t a, char32_t b, char32_t c) {
    auto in = [](char32_t x, char32_t first, char32_t last) { return x >= first && x <= last; };
    if (font::about(b).kind != font::Kind::letter) return false;
    if (in(b, 0xe00, 0xeff)) {
        auto thai = [](char32_t x) { return x & ~char32_t{0x80}; }; // Lao has the same order
        char32_t before = thai(a), next = thai(b);
        return !in(before, 0xe40, 0xe44) && !in(next, 0xe2f, 0xe33) && next != 0xe45 && next != 0xe46;
    }
    if (in(b, 0x1780, 0x17ff)) return a != 0x17d2;
    return in(b, 0x1000, 0x109f) && a != 0x1039 && c != 0x1039 && c != 0x103a && c != 0x1037; // with these after it, it ends a syllable
}

static bool can_break(char32_t before, char32_t a, char32_t b) {
    auto among = [](char32_t c, std::u32string_view set) { return set.find(c) != set.npos; };
    auto digit = [](char32_t c) { return c >= '0' && c <= '9'; };
    auto in_word = [&](char32_t c) { return digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= 0xc0 && (c < 0x2000 || c > 0x206f)); };
    auto wide = [](char32_t c) {
        return (c >= 0x2e80 && c < 0xa000) || (c >= 0xac00 && c < 0xd7b0) || (c >= 0xf900 && c < 0xfb00) || (c >= 0xff00 && c < 0xff61) || (c >= 0x20000 && c < 0x40000);
    };
    if (a == 0x2060 || a == 0xfeff || a == 0xa0 || b == 0xa0) return false; // these are there to prevent it
    if (a == 0x200b) return true;                                           // and this to allow it
    if (a == '-' || a == 0x2010 || a == 0x2013) return in_word(before) && in_word(b) && !digit(b); // not in 2026-12-28
    if (a == 0x2014) return in_word(b);
    if (a == 0xf0b) return !(b >= 0xf0d && b <= 0xf12); // the end of a syllable in Tibetan
    if (!wide(a) && !wide(b)) return false;
    if (among(a, U"([{\u2018\u201c\u3008\u300a\u300c\u300e\u3010\u3014\uff08\uff3b\uff5b")) return false;
    if ((b >= 0x300 && b < 0x370) || b == 0x3099 || b == 0x309a) return false; // accents
    return !among(b, U")]}.,:;!?\u2019\u201d\u2026\u3001\u3002\u3005\u3009\u300b\u300d\u300f\u3011\u3015\u30fb\u30fc"
                     U"\uff01\uff09\uff0c\uff0e\uff1a\uff1b\uff1f\uff3d\uff5d"
                     U"\u3041\u3043\u3045\u3047\u3049\u3063\u3083\u3085\u3087\u308e\u30a1\u30a3\u30a5\u30a7\u30a9\u30c3\u30e3\u30e5\u30e7\u30ee");
}

Path Font::text(std::string_view text, Vec2 start, float size, Direction direction) const {
    Path path;
    for (const Glyph &g : glyphs(text, start, size, direction)) add_outline(g, size, path);
    return path;
}

std::vector<Glyph> Font::glyphs(std::string_view text, Vec2 start, float size, Direction direction) const {
    const Data &d = *data_;
    std::vector<Glyph> glyphs;
    glyphs.reserve(text.size());
    float scale = size / d.units, height = line_height(size);
    each_line(text, [&](std::string_view line, int number) {
        int x = 0;
        for (const font::Placed &g : lay_out(line, runs_left(line, direction)).glyphs) {
            if (g.glyph >= 0) glyphs.push_back({g.glyph, {start.x + static_cast<float>(x + g.x) * scale, start.y + static_cast<float>(number) * height - static_cast<float>(g.y) * scale}, g.font});
            x += g.advance;
        }
    });
    return glyphs;
}

void Font::add_outline(const Glyph &glyph, float size, Path &path) const {
    const Data &d = data(glyph.font);
    float scale = size / d.units;
    Affine to = {scale, 0, 0, -scale, glyph.at.x, glyph.at.y};
    d.add_outline(glyph.id, to, path);
}

void Font::draw_in_color(std::vector<Glyph> &glyphs, float size, const Paint &paint, const Affine &transform, Scene &scene) const {
    Color text; // that of the text, for the parts of some glyphs
    if (auto *color = std::get_if<Color>(&paint)) text = *color;
    const float pixels = size * std::max(std::hypot(transform.a, transform.b), std::hypot(transform.c, transform.d));
    const Data *d = nullptr;
    int last = -1;
    std::erase_if(glyphs, [&](const Glyph &g) {
        if (g.font != last) d = &data(last = g.font);
        if (!d->color) return false;
        std::optional<font::ColorPicture> p = d->color->find(g.id, pixels, text);
        if (p) scene.picture(p->picture, g.at + p->corner * size, p->size * size, text.a, transform);
        return p.has_value();
    });
}

Path Font::outline(const Glyph &glyph, float size) const {
    Path path;
    add_outline(glyph, size, path);
    return path;
}

static int width_of(const std::vector<font::Placed> &glyphs) {
    int width = 0;
    for (const font::Placed &g : glyphs) width += g.advance;
    return width;
}

float Font::width(std::string_view text, float size) const {
    int widest = 0;
    each_line(text, [&](std::string_view line, int) { widest = std::max(widest, width_of(lay_out(line, runs_left(line, Direction::automatic)).glyphs)); });
    return static_cast<float>(widest) * size / data_->units;
}

std::vector<std::string_view> Font::lines(std::string_view text, float size, float width) const {
    std::vector<std::string_view> lines;
    // A bit more than the width: rounding must not break text in the width that it has.
    const double most = (static_cast<double>(width) + static_cast<double>(size) * 0.001) * static_cast<double>(data_->units) / static_cast<double>(size);
    each_line(text, [&](std::string_view line, int) {
        // How wide everything before each byte is, and where glyphs begin. Between those, no line ends.
        bool left = runs_left(line, Direction::automatic);
        std::vector<int> before(line.size() + 1);
        std::vector<bool> begins(line.size() + 1);
        for (const font::Placed &g : lay_out(line, left).glyphs) {
            before[g.cluster + 1] += g.advance;
            begins[g.cluster] = true;
        }
        for (std::size_t i = 0; i < line.size(); i++) before[i + 1] += before[i];
        // Glyphs change a bit when others are no longer next to them. Near the limit, that counts.
        auto fits = [&](std::size_t from, std::size_t to) {
            double w = before[to] - before[from];
            if (std::abs(w - most) < static_cast<double>(data_->units)) w = width_of(lay_out(line.substr(from, to - from), left).glyphs);
            return w <= most;
        };
        struct Place { std::size_t end = 0, next = 0; }; // to break: after the text up to end, what follows begins at next
        Place good, poor;
        std::size_t start = 0, end = 0; // of the line, of its text so far
        bool space = false;
        char32_t previous = 0, last = 0;
        auto check = [&] { // at the end of a word
            for (const Place &p : {good, poor}) {
                if (p.end <= start) continue;
                if (fits(start, end)) return;
                lines.push_back(line.substr(start, p.end - start));
                start = p.next;
            }
        };
        for (std::size_t at = 0; at < line.size();) {
            std::size_t begin = at;
            char32_t c = font::next_character(line, at);
            if (c == ' ' || c == '\t') { space = true; continue; }
            if (c < 32 || font::is_ignorable(c)) {
                if (c == 0x200b || c == 0x2060 || c == 0xfeff) last = c;
                continue;
            }
            if (end > start && begins[begin]) {
                std::size_t after = at;
                bool can = space || can_break(previous, last, c);
                if (can || (c >= 0xe00 && c < 0x1800 && can_split(last, c, at < line.size() ? font::next_character(line, after) : 0))) {
                    check();
                    poor = {end, begin};
                    if (can) good = poor;
                }
            }
            space = false;
            end = at;
            previous = last;
            last = c;
        }
        check();
        lines.push_back(line.substr(start, std::max(start, end) - start));
    });
    return lines;
}

// ---- text fields ----

std::vector<std::size_t> cursor_stops(std::string_view text) {
    std::vector<std::size_t> stops;
    char32_t before = 0;
    bool joined = false, flag = false; // the characters before ask for a consonant to become part of them; one half of a flag
    for (std::size_t at = 0; at < text.size();) {
        std::size_t begin = at;
        char32_t c = font::next_character(text, at);
        font::Character about = font::about(c);
        bool consonant = about.role == font::Role::consonant || about.role == font::Role::ra, picture = (c >= 0x2190 && c < 0x2c00) || c >= 0x1f000;
        // In most scripts with such signs, but Sinhala wants a joiner after its own.
        if (c == 0x200d && font::about(before).part == font::Part::HVM) joined = true;
        else if (joined && about.role == font::Role::other) consonant = about.part == font::Part::B;
        bool second = flag && c >= 0x1f1e6 && c <= 0x1f1ff;
        bool inside = (about.is_mark() && c != 0xe33 && c != 0xeb3) || c == 0x200d || c == 0x200c || (c >= 0x1f3fb && c <= 0x1f3ff) || (c >= 0xe0020 && c <= 0xe007f) ||
                      (joined && consonant) || (before == 0x200d && picture) || second || (c == '\n' && before == '\r');
        if (!inside || !begin) stops.push_back(begin);
        flag = !second && c >= 0x1f1e6 && c <= 0x1f1ff;
        if (about.role == font::Role::virama || (about.role == font::Role::other && (about.part == font::Part::H || about.part == font::Part::IS || about.part == font::Part::Sk))) joined = true;
        else if (c != 0x200d && about.role != font::Role::nukta) joined = false;
        before = c;
    }
    stops.push_back(text.size());
    return stops;
}

// A part of a line that a cursor can stand before and after, from left to right.
struct Part {
    std::size_t from, to; // in the text
    float left, right;
    bool runs_left;
};

static std::vector<Part> parts_of(const std::vector<font::Placed> &glyphs, std::string_view line, float scale) {
    std::vector<std::size_t> starts, stops = cursor_stops(line);
    for (const font::Placed &g : glyphs) starts.push_back(g.cluster);
    std::sort(starts.begin(), starts.end());
    if (!starts.empty()) starts.front() = 0;
    std::vector<Part> parts;
    int x = 0;
    for (std::size_t i = 0; i < glyphs.size();) {
        std::uint32_t cluster = glyphs[i].cluster;
        int width = 0;
        bool to_left = glyphs[i].left;
        for (; i < glyphs.size() && glyphs[i].cluster == cluster; i++) width += glyphs[i].advance;
        auto end = std::upper_bound(starts.begin(), starts.end(), std::size_t{cluster});
        std::size_t from = end == starts.begin() ? cluster : *(end - 1), to = end == starts.end() ? line.size() : *end;
        // A ligature has a stop after each of its letters.
        std::vector<std::size_t> within = {from};
        for (auto s = std::upper_bound(stops.begin(), stops.end(), from); s != stops.end() && *s < to; s++) within.push_back(*s);
        within.push_back(to);
        std::size_t n = within.size() - 1;
        for (std::size_t k = 0; k < n; k++) {
            std::size_t p = to_left ? n - 1 - k : k;
            auto place = [&](std::size_t part) { return (static_cast<float>(x) + static_cast<float>(width) * static_cast<float>(part) / static_cast<float>(n)) * scale; };
            parts.push_back({within[p], within[p + 1], place(k), place(k + 1), to_left});
        }
        x += width;
    }
    return parts;
}

float Font::cursor(std::string_view line, std::size_t at, float size, Direction direction) const {
    bool left = runs_left(line, direction);
    std::vector<Part> parts = parts_of(lay_out(line, left).glyphs, line, size / data_->units);
    for (const Part &p : parts) if (at >= p.from && at < p.to) return p.runs_left ? p.right : p.left;
    return parts.empty() || left ? 0 : parts.back().right; // the end of the line, whichever way its last word runs
}

std::size_t Font::byte_at(std::string_view line, float x, float size, Direction direction) const {
    bool left = runs_left(line, direction);
    std::vector<Part> parts = parts_of(lay_out(line, left).glyphs, line, size / data_->units);
    if (parts.empty() || x < 0) return left ? line.size() : 0;
    if (x >= parts.back().right) return left ? 0 : line.size();
    const Part *here = &parts.front();
    for (const Part &p : parts) if (p.left <= x && p.right > p.left) here = &p;
    return (x < (here->left + here->right) / 2) != here->runs_left ? here->from : here->to;
}

std::vector<Font::Span> Font::selection(std::string_view line, std::size_t from, std::size_t to, float size, Direction direction) const {
    std::vector<Span> spans;
    for (const Part &p : parts_of(lay_out(line, runs_left(line, direction)).glyphs, line, size / data_->units)) {
        if (p.from < from || p.from >= to || p.right <= p.left) continue;
        if (!spans.empty() && spans.back().right >= p.left) spans.back().right = p.right;
        else spans.push_back({p.left, p.right});
    }
    return spans;
}

float Font::ascent(float size) const { return static_cast<float>(data_->ascent) * size / data_->units; }
float Font::descent(float size) const { return static_cast<float>(data_->descent) * size / data_->units; }
float Font::line_height(float size) const { return static_cast<float>(data_->ascent + data_->descent + data_->gap) * size / data_->units; }
bool Font::has(char32_t character) const { return data_->characters.glyph(character) != 0 || (others_ && others_->has(*data_, character)); }

} // namespace gesso

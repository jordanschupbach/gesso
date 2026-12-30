// Which font each part of a text is from, if one alone does not have all of its letters.
#include "face.h"
#include <algorithm>
#include <stdexcept>

namespace gesso {

using font::Kind;
using Letter = font::Shaper::Letter;

// Whether a font can show these letters. It can also have the parts of one, or the whole.
template <class Data> static bool shows(const Data &data, const std::vector<Letter> &letters, std::size_t from, std::size_t to) {
    bool all = true;
    for (std::size_t i = from; i < to && all; i++) all = data.has(letters[i].character) || font::is_ignorable(letters[i].character);
    // Fonts for emoji can have digits that are only there for keys, without a picture.
    if (all && to - from == 1 && data.color && !data.has_outlines) return data.color->has(data.characters.glyph(letters[from].character));
    if (all) return true;
    std::vector<font::Placed> out;
    data.shaper().shape(&letters[from], to - from, letters[from].about.script, false, out);
    return std::none_of(out.begin(), out.end(), [](const font::Placed &g) { return g.glyph == 0; });
}

// Whether what a reader sees as one is an emoji in color: some are by themselves, and others if a
// character says so, or a tone of skin or a key around them. Another character asks for none.
static bool wants_color(const std::vector<Letter> &letters, std::size_t from, std::size_t to) {
    int picture = letters[from].about.picture;
    for (std::size_t i = from + 1; i < to && picture; i++) {
        char32_t c = letters[i].character;
        if (c == 0xfe0e && i == from + 1) return false;
        if (c == 0xfe0f || c == 0x20e3 || (c >= 0x1f3fb && c <= 0x1f3ff)) return true;
    }
    return picture == 2;
}

const Font::Data *Font::Others::load(std::size_t i) {
    Face &face = faces[i];
    if (!face.data && !face.where.file.empty()) {
        try {
            face.data = Data::open(face.where);
        } catch (const std::runtime_error &) {
        }
        face.where = {};
    }
    return face.data.get();
}

const Font::Data &Font::Others::data(int number) {
    std::lock_guard lock(mutex_);
    return *faces[static_cast<std::size_t>(number - 1)].data;
}

// The number of a font for these letters: 0 is the own one, and -1 if there is none.
int Font::Others::find(const Data &own, const Letters &letters, std::size_t from, std::size_t to, bool color) {
    std::u32string characters;
    for (std::size_t i = from; i < to; i++) if (!font::is_ignorable(letters[i].character)) characters += letters[i].character;
    if (characters.empty()) return -1;
    std::lock_guard lock(mutex_);
    if (chosen_.size() > 5000) chosen_.clear();
    auto [known, is_new] = chosen_.try_emplace((color ? U"c" : U"t") + characters, -1);
    if (is_new) known->second = find_new(own, letters, from, to, characters, color);
    return known->second;
}

int Font::Others::find_new(const Data &own, const Letters &letters, std::size_t from, std::size_t to, const std::u32string &characters, bool color) {
    for (bool any : {false, true}) { // letters are rather not from a font for emoji
        if (own.traits.color == color && shows(own, letters, from, to)) return 0;
        for (std::size_t i = 0; i < named; i++)
            if (const Data *data = load(i); data && (data->traits.color == color || any) && shows(*data, letters, from, to)) return static_cast<int>(i) + 1;
        if (color) break;
    }
    if (!system) return -1;
    std::shared_ptr<const Data> data;
    font::Found found = font::find_with(characters, own.traits, color, [&](const font::Found &where) {
        try {
            data = Data::open(where);
            return shows(*data, letters, from, to);
        } catch (const std::runtime_error &) {
            return false;
        }
    });
    if (found.file.empty()) return -1;
    for (std::size_t i = named; i < faces.size(); i++) if (faces[i].data == data) return static_cast<int>(i) + 1;
    faces.push_back({{}, data});
    return static_cast<int>(faces.size());
}

void Font::Others::choose(const Data &own, font::Line &line) {
    const Letters &letters = line.letters;
    if (std::all_of(letters.begin(), letters.end(), [&](const Letter &l) { return l.character < 128 ? own.has_ascii[l.character] : !l.about.picture && l.character != 0xfe0f && l.character != 0x20e3 && own.has(l.character); })) return;
    std::vector<font::Line::Run> runs;
    for (const font::Line::Run &run : line.runs) {
        auto add = [&](std::size_t from, std::size_t to, int number) {
            if (runs.empty() || from == run.from || runs.back().font != number) runs.push_back({from, to, run.script, run.level, number});
            else runs.back().to = to;
        };
        bool words = font::joins_words(run.script);
        auto in_word = [&](std::size_t i) { return letters[i].about.kind == Kind::letter || letters[i].about.kind == Kind::format || letters[i].about.is_mark(); };
        for (std::size_t from = run.from, to; from < run.to; from = to) {
            auto end_of_one = [&](std::size_t i) { do i++; while (i < run.to && line.continues(i)); return i; };
            to = end_of_one(from);
            if (wants_color(letters, from, to))
                if (int number = find(own, letters, from, to, true); number >= 0) { add(from, to, number); continue; }
            std::size_t one = to;
            if (words && in_word(from)) while (to < run.to && in_word(to)) to++;
            if (shows(own, letters, from, to)) { add(from, to, 0); continue; }
            int number = find(own, letters, from, to, false);
            if (number < 0 && to != one) { // no font has the whole word
                to = one;
                number = shows(own, letters, from, to) ? 0 : find(own, letters, from, to, false);
            }
            if (number < 0) number = find(own, letters, from, from + 1, false); // at least the letter, without its accents
            add(from, to, std::max(number, 0));
        }
    }
    line.runs = std::move(runs);
}

bool Font::Others::has(const Data &own, char32_t c) {
    Letters letters = {{c, 0, font::about(c)}};
    return shows(own, letters, 0, 1) || find(own, letters, 0, 1, false) >= 0;
}

Font Font::with_fallback(const Font &other) const {
    Font font;
    font.data_ = data_;
    font.others_ = std::make_shared<Others>();
    auto add = [&](const Font &from) {
        if (!from.others_) return;
        font.others_->faces.insert(font.others_->faces.end(), from.others_->faces.begin(), from.others_->faces.begin() + static_cast<std::ptrdiff_t>(from.others_->named));
        font.others_->system |= from.others_->system;
    };
    add(*this);
    font.others_->faces.push_back({{}, other.data_});
    add(other);
    font.others_->named = font.others_->faces.size();
    return font;
}

} // namespace gesso

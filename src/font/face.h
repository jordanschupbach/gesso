// What a Font consists of: one font of a file, and others for the letters that it lacks.
#pragma once
#include "color.h"
#include "find.h"
#include "shape.h"
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <tuple>
#include <vector>

namespace gesso {

namespace font {

// One font of a file, at one place between the extremes if it is variable.
struct Face {
    using File = std::shared_ptr<const std::vector<std::uint8_t>>;
    // Throws std::runtime_error if there is no such font. Settings for axes that it does not have
    // are ignored, and others have their usual value; but the weight is 400, if it can be.
    Face(File file, int index, const Settings &settings = {});
    Face(const Face &) = delete;

    File file;
    int index;
    std::vector<Axis> axes;
    std::vector<float> values; // of the axes
    Place place;

    Bytes hmtx, gdef, gsub, gpos, kern;
    CharacterMap characters;
    TrueTypeOutlines truetype;
    CffOutlines cff;
    bool is_cff = false, has_outlines = false; // some fonts have only pictures
    std::unique_ptr<const ColorGlyphs> color; // or null
    int glyphs = 0, metrics = 0;
    float units = 1000; // the font's own units in the size of the font
    int ascent = 0, descent = 0, gap = 0;
    Traits traits;
    bool has_ascii[128] = {}; // for most text, no other font is needed

    bool has(char32_t c) const { return c < 128 ? has_ascii[c] : characters.glyph(c) != 0; }
    void add_outline(int glyph, const Affine &to, Path &path) const {
        if (is_cff) cff.add(glyph, to, path);
        else if (has_outlines) truetype.add(glyph, to, path);
    }
    int advance(int glyph) const;

    // What lays out text; made when it is first needed.
    const Shaper &shaper() const;

private:
    Bytes hvar_;
    VariationStore widths_;
    mutable std::once_flag once_;
    mutable std::unique_ptr<const Shaper> shaper_;
};

} // namespace font

struct Font::Data : font::Face {
    using Face::Face;
    // Fonts of the system share what they read. This says in its errors which file it was.
    static std::shared_ptr<const Data> open(const font::Found &where);
};

// The glyphs of a line from left to right, all in the units of the first font.
struct Font::Laid {
    std::vector<font::Placed> glyphs;
};

// The other fonts have the numbers from 1 on. Those that were named come first and are asked in
// their order; the system's are added when some text needs them.
struct Font::Others {
    struct Face {
        font::Found where;                // of a file that has not been read yet
        std::shared_ptr<const Data> data; // null: could not be read, if there is no file either
    };

    // Says for each part of a line which font it is from, for which runs are divided.
    void choose(const Data &own, font::Line &line);
    const Data &data(int number); // 1 and so on
    bool has(const Data &own, char32_t c);

    std::vector<Face> faces;
    std::size_t named = 0;
    bool system = false; // whether to look for more

private:
    using Letters = std::vector<font::Shaper::Letter>;
    int find(const Data &own, const Letters &letters, std::size_t from, std::size_t to, bool color);
    int find_new(const Data &own, const Letters &letters, std::size_t from, std::size_t to, const std::u32string &characters, bool color);
    const Data *load(std::size_t face);

    std::mutex mutex_;
    std::map<std::u32string, int> chosen_;
};

} // namespace gesso

#include "face.h"
#include "file.h"
#include <cmath>
#include <stdexcept>
#include <utility>

namespace gesso::font {

Face::Face(File from, int number, const Settings &settings) : file(std::move(from)), index(number) {
    Bytes all = {file->data(), file->size()};
    if (index < 0 || index >= count(all)) throw std::runtime_error(count(all) ? "there is no font with this number in the file" : "this is not a font file");
    auto table = [&](const char *tag) { return font::table(all, index, tag); };
    Bytes head = table("head"), hhea = table("hhea"), os2 = table("OS/2"), glyf = table("glyf"), cff1 = table("CFF "), cff2 = table("CFF2");

    axes = read_axes(table("fvar"));
    for (const Axis &a : axes) {
        float value = a.tag == tag("wght") ? 400 : a.usual;
        for (auto [name, wanted] : settings) if (name == a.tag) value = wanted;
        values.push_back(std::clamp(value, a.least, a.most));
    }
    place = find_place(axes, values, table("avar"));

    hmtx = table("hmtx");
    glyphs = table("maxp").u16(4);
    metrics = std::min(hhea.u16(34), glyphs);
    characters = CharacterMap(table("cmap"));
    gdef = table("GDEF"), gsub = table("GSUB"), gpos = table("GPOS"), kern = table("kern");
    is_cff = cff1 || cff2;
    if (is_cff) cff = CffOutlines(cff2 ? cff2 : cff1, static_cast<bool>(cff2), place);
    else if (glyf) {
        truetype = TrueTypeOutlines(glyf, table("loca"), hmtx, head.u16(50) != 0, glyphs, metrics);
        truetype.vary(table("gvar"), place);
    }
    has_outlines = is_cff || glyf;
    if (int u = head.u16(18)) units = static_cast<float>(u);
    hvar_ = table("HVAR");
    if (hvar_.u32(4)) widths_ = VariationStore(hvar_.from(hvar_.u32(4)), place);

    ascent = hhea.i16(4);
    descent = -hhea.i16(6);
    gap = hhea.i16(8);
    if ((os2.u16(62) & 128) || (!ascent && !descent)) { // the font prefers these
        ascent = os2.i16(68);
        descent = -os2.i16(70);
        gap = os2.i16(72);
    }
    if (Bytes mvar = table("MVAR"); mvar && !place.empty()) {
        VariationStore changes(mvar.follow(10), place);
        auto change = [&](const char *name) {
            const std::size_t each = static_cast<std::size_t>(mvar.u16(6));
            int i = search(mvar.u16(8), tag(name), [&](int k) { return mvar.u32(12 + each * static_cast<std::size_t>(k)); });
            Bytes r = mvar.from(12 + each * static_cast<std::size_t>(std::max(i, 0)));
            return i < 0 ? 0 : static_cast<int>(std::round(changes.change(r.u16(4), r.u16(6))));
        };
        ascent += change("hasc"), descent -= change("hdsc"), gap += change("hlgp");
    }

    ColorGlyphs::Tables tables = {table("COLR"), table("CPAL"), table("CBLC"), table("CBDT"), table("sbix")};
    if (tables.colr || tables.cblc || tables.sbix)
        color = std::make_unique<ColorGlyphs>(tables, glyphs, units, [this](int glyph, const Affine &to, Path &path) { add_outline(glyph, to, path); });
    else if (!has_outlines) throw std::runtime_error("the font has no outlines");
    traits = read_traits(os2, table("post"), color != nullptr);
    Settings now;
    for (std::size_t i = 0; i < axes.size(); i++) now.push_back({axes[i].tag, values[i]});
    traits.set(now);
    for (char32_t c = 0; c < 128; c++) has_ascii[c] = c < 32 || characters.glyph(c);
}

int Face::advance(int glyph) const {
    if (glyph < 0 || !metrics) return 0;
    const int usual = hmtx.u16(4 * static_cast<std::size_t>(std::min(glyph, metrics - 1)));
    if (place.empty()) return usual;
    if (!hvar_) return has_outlines && !is_cff ? std::max(static_cast<int>(std::round(truetype.advance(glyph))), 0) : usual;
    auto [list, item] = find_change(hvar_.u32(8) ? hvar_.from(hvar_.u32(8)) : Bytes{}, static_cast<std::uint32_t>(glyph));
    return std::max(usual + static_cast<int>(std::round(widths_.change(list, item))), 0);
}

const Shaper &Face::shaper() const {
    std::call_once(once_, [&] {
        Metrics widths = {hmtx, metrics};
        if (!place.empty()) widths.varied = [this](int glyph) { return advance(glyph); };
        shaper_ = std::make_unique<Shaper>(characters, widths, glyphs, static_cast<int>(units), gdef, gsub, gpos, kern, place);
    });
    return *shaper_;
}

} // namespace gesso::font

namespace gesso {

std::shared_ptr<const Font::Data> Font::Data::open(const font::Found &where) {
    static std::mutex mutex;
    static std::map<std::string, std::weak_ptr<const std::vector<std::uint8_t>>> files;
    static std::map<std::tuple<std::string, int, font::Settings>, std::weak_ptr<const Data>> all;
    std::lock_guard lock(mutex);
    std::weak_ptr<const Data> &known = all[{where.file, where.index, where.settings}];
    if (std::shared_ptr<const Data> data = known.lock()) return data;
    std::weak_ptr<const std::vector<std::uint8_t>> &known_file = files[where.file];
    File file = known_file.lock();
    if (!file) known_file = file = std::make_shared<const std::vector<std::uint8_t>>(read_file(where.file));
    try {
        auto data = std::make_shared<const Data>(std::move(file), where.index, where.settings);
        known = data;
        return data;
    } catch (const std::runtime_error &e) {
        throw std::runtime_error(where.file + ": " + e.what());
    }
}

} // namespace gesso

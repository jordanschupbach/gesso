// The fonts of the system. What there is, is read once.
#pragma once
#include "gesso.h"
#include "tables.h"
#include "variation.h"
#include <functional>
#include <string_view>

namespace gesso::font {

// What a font looks like.
struct Traits {
    int weight = 400, width = 5; // 700 is bold; 5 is normal
    bool italic = false, fixed = false, serif = false, color = false; // fixed: all letters have one width
    void set(const Settings &settings); // of a variable font
};
Traits traits_of(FontStyle style);
// How to get this from a variable font. It ignores the axes that it does not have.
Settings settings_for(const Traits &wanted);
Traits read_traits(Bytes os2, Bytes post, bool color);

struct Found {
    std::string file; // empty if there is none
    int index = 0;
    Settings settings = {}; // of a variable font
};
Found find(const std::string &family, FontStyle style); // the closest style

// The font with all these characters that goes best with one that looks like this, in color or
// not. It must be accepted, for which the best ones are tried.
Found find_with(std::u32string_view characters, const Traits &like, bool color, const std::function<bool(const Found &)> &accept);

} // namespace gesso::font

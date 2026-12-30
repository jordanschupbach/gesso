// The order of text that runs both ways, such as Arabic with English names: the Unicode
// Bidirectional Algorithm, for one line.
#pragma once
#include "unicode.h"
#include <string_view>
#include <vector>

namespace gesso::font {

// Which way text runs: that of its first letter, if there is one.
bool runs_left(std::u32string_view text, bool otherwise = false);

// The level of each character: even ones run to the right and odd ones to the left, inside
// of text with a lower level. The level of the line itself is 0 or 1.
std::vector<std::uint8_t> levels(std::u32string_view line, bool to_the_left);

// The numbers of the parts of a line with these levels, from left to right.
std::vector<std::size_t> visual_order(const std::vector<std::uint8_t> &levels);

} // namespace gesso::font

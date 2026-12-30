// The syllables of scripts from South and Southeast Asia whose parts are not drawn in the order
// in which they are written, other than those in indic.cpp: Khmer, Burmese, and the many that
// share one set of rules, such as Tibetan, Sinhala and Javanese.
#pragma once
#include "shape.h"

namespace gesso::font {

// The lowest bits of the number of a syllable say what it is.
namespace syllable {
constexpr std::uint32_t other = 0, broken = 1, whole = 2, number = 3, kinds = 3;
}

void reorder_khmer(const Plan &plan, Items &items, int circle); // finds the syllables as well

void find_burmese(Items &items);
void reorder_burmese(const Plan &plan, Items &items, int circle);

void find_universal(const Plan &plan, Items &items);
void forget_replaced(Items &items);
void found_reph(const Plan &plan, Items &items);   // what the font did with the features for
void found_before_base(Items &items);              // an r at the start, and for letters on the left
void reorder_universal(const Plan &plan, Items &items, int circle);

// Puts the vowel am of Thai and Lao into two parts: a ring over the letter, below its tone, and
// what follows. For old Thai fonts, it also chooses the forms of marks that do not collide.
void prepare_thai(const Plan &plan, const CharacterMap &characters, std::vector<Item> &items);

} // namespace gesso::font

// Variable fonts: one file with all weights, and maybe widths and others. Numbers in it change
// with the place between the extremes that is wanted.
#pragma once
#include "bytes.h"
#include <cstdint>
#include <utility>
#include <vector>

namespace gesso::font {

struct Axis {
    std::uint32_t tag; // such as "wght"
    float least, usual, most;
};
std::vector<Axis> read_axes(Bytes fvar);

// Axes and where on them, in the numbers that people use, such as 700 for bold.
using Settings = std::vector<std::pair<std::uint32_t, float>>;

// The same for each axis of a font, from -1 to 1, with 0 for the usual. Empty if all are 0.
using Place = std::vector<float>;
Place find_place(const std::vector<Axis> &axes, const std::vector<float> &values, Bytes avar);
inline float coordinate(const Place &place, std::size_t axis) { return axis < place.size() ? place[axis] : 0; }

// How numbers change, for several tables. Each belongs to some regions between the extremes, and has a
// change for each of them, which counts more the closer the place is to the middle of the region.
class VariationStore {
public:
    VariationStore() = default;
    VariationStore(Bytes store, const Place &place);
    float change(int list, int item) const;
    // For the numbers in a list, how much each of their changes counts.
    std::vector<float> factors(int list) const;

private:
    Bytes list(int i) const;
    Bytes store_;
    std::vector<float> regions_;
};

// Which number of a store is for a glyph or such, if the table has a list for it.
std::pair<int, int> find_change(Bytes map, std::uint32_t index);

} // namespace gesso::font

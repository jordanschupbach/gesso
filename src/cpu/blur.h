// The blur that groups.h describes, on the CPU.
#pragma once
#include "gesso.h"
#include "groups.h"
#include <cstdint>
#include <vector>

namespace gesso::cpu {

class Blurrer {
public:
    // Pixels are those of the area around, in rows from its top left corner. All that is not 0 is
    // where something was drawn. Only_alpha leaves the colors out, which is faster. The result
    // is that of the steps, until the next call.
    const Image &run(const std::uint32_t *pixels, const Area &around, const Area &drawn, const Blur &blur, const BlurSteps &steps,
                     bool only_alpha);

private:
    template <class Sum> void make_smaller(const std::uint32_t *pixels, std::ptrdiff_t stride, const Area &around, const Area &drawn, int factor, const BlurSteps &steps);
    template <class Sum> void filter(const std::uint32_t *from, std::ptrdiff_t stride, const Blur &blur, const BlurSteps &steps);

    std::vector<std::uint32_t> small_, across_, weights_;
    Image result_{0, 0};
    std::vector<std::uint64_t> sums_;
};

} // namespace gesso::cpu

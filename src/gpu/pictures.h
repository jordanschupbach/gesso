// Chooses which pictures stay in the memory of the GPU from frame to frame, in one buffer for
// all. That is done for those that are drawn in two frames in a row: the first time, a frame
// only gets the part that is seen, so that pictures that are new each time cost no more.
#pragma once
#include "gesso.h"
#include <cstdint>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace gesso::gpu {

class KeptPictures {
public:
    struct Upload { // width + 65536 * height goes to this place in the buffer, and then the pixels
        const Image *image;
        std::uint32_t place;
    };
    struct Need {
        const Image *image;
        bool kept = false;
        std::uint32_t place = 0; // in the buffer, if it is there
    };
    using Needs = std::unordered_map<std::uint64_t, Need>; // by the number of the image

    // The largest size of the buffer. Sizes and places are in units of 32 bits.
    void limit(std::uint32_t size) { limit_ = size; }
    // Finds places for what a frame needs, and what has to be written before it is drawn.
    void choose(Needs &needs, std::vector<Upload> &uploads);
    // Another size than the last time means that everything is written again.
    std::uint32_t size() const { return size_; }
    void forget(); // everything, for when the last uploads may not have happened

private:
    struct Entry {
        std::uint64_t image;
        std::uint32_t size;
        std::uint64_t frame; // the last one that needed it
    };
    static std::size_t size_of(const Need &need) { return need.image->pixels.size() + 1; }
    bool put(std::uint64_t image, Need &need, std::vector<Upload> &uploads);
    bool remove_oldest();

    std::uint32_t limit_ = 1 << 26, size_ = 0; // at most 256 MB
    std::map<std::uint32_t, Entry> entries_;   // by their place
    std::unordered_map<std::uint64_t, std::uint32_t> places_;
    std::unordered_set<std::uint64_t> last_; // what the last frame needed
    std::uint64_t frame_ = 0;
};

} // namespace gesso::gpu

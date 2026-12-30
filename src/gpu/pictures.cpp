#include "gpu/pictures.h"
#include <algorithm>

namespace gesso::gpu {

void KeptPictures::forget() {
    entries_.clear();
    places_.clear();
}

void KeptPictures::choose(Needs &needs, std::vector<Upload> &uploads) {
    uploads.clear();
    frame_++;
    std::vector<std::pair<const std::uint64_t, Need> *> wanted;
    std::size_t all = 0;
    for (auto &need : needs) {
        auto found = places_.find(need.first);
        if (found != places_.end()) {
            entries_[found->second].frame = frame_;
            need.second.kept = true;
            need.second.place = found->second;
        } else if (last_.contains(need.first) && size_of(need.second) <= limit_) wanted.push_back(&need);
        else continue;
        all += size_of(need.second);
    }
    last_.clear();
    for (const auto &need : needs) last_.insert(need.first);

    for (std::size_t i = 0; i < wanted.size(); i++) {
        if (put(wanted[i]->first, wanted[i]->second, uploads)) continue;
        if (size_ < limit_) { // a larger buffer, which begins empty
            size_ = static_cast<std::uint32_t>(std::min<std::size_t>(std::max<std::size_t>({all, size_ * std::size_t{2}, 1 << 20}), limit_));
            forget();
            uploads.clear();
            wanted.clear();
            for (auto &need : needs)
                if (need.second.kept || (last_.contains(need.first) && size_of(need.second) <= limit_)) wanted.push_back(&need), need.second.kept = false;
            i = static_cast<std::size_t>(-1);
        } else if (remove_oldest()) i--; // and try again
    }
}

// Takes the first gap that is large enough, if there is one.
bool KeptPictures::put(std::uint64_t image, Need &need, std::vector<Upload> &uploads) {
    std::size_t place = 0, size = size_of(need);
    for (const auto &[start, entry] : entries_) {
        if (start - place >= size) break;
        place = start + std::size_t{entry.size};
    }
    if (place + size > size_) return false;
    need.kept = true;
    need.place = static_cast<std::uint32_t>(place);
    entries_[need.place] = {image, static_cast<std::uint32_t>(size), frame_};
    places_[image] = need.place;
    uploads.push_back({need.image, need.place});
    return true;
}

// What has not been needed for the longest time; false if this frame needs everything.
bool KeptPictures::remove_oldest() {
    auto oldest = std::min_element(entries_.begin(), entries_.end(), [](const auto &a, const auto &b) { return a.second.frame < b.second.frame; });
    if (oldest == entries_.end() || oldest->second.frame == frame_) return false;
    places_.erase(oldest->second.image);
    entries_.erase(oldest);
    return true;
}

} // namespace gesso::gpu

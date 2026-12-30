#include "gesso.h"
#include "pixels.h"
#include <algorithm>
#include <atomic>
#include <mutex>
#include <stdexcept>

namespace gesso {

struct Picture::Data {
    Image image;
    std::uint64_t id;
    bool opaque;
    int levels = 1;
    mutable std::vector<Image> smaller; // level 1 and so on, once they are needed
    mutable std::once_flag made;
    explicit Data(Image from) : image(std::move(from)) {
        static std::atomic<std::uint64_t> last = 0;
        id = ++last;
    }
};

Picture::Picture(Image image) {
    if (image.width > 65535 || image.height > 65535) throw std::runtime_error("the picture is too large");
    auto d = std::make_shared<Data>(std::move(image));
    d->opaque = std::all_of(d->image.pixels.begin(), d->image.pixels.end(), [](std::uint32_t p) { return p >> 24 == 255; });
    for (int side = std::max(d->image.width, d->image.height); side > 1; side = (side + 1) / 2) d->levels++;
    data_ = std::move(d);
}

Picture Picture::load(const std::string &file) { return Picture(Image::load(file)); }

Vec2 Picture::size() const { return {static_cast<float>(data_->image.width), static_cast<float>(data_->image.height)}; }
bool Picture::opaque() const { return data_->opaque; }
std::uint64_t Picture::id() const { return data_->id; }
int Picture::levels() const { return data_->levels; }

// Each pixel is the mean of four. If a side is odd, the last ones count twice.
static Image halve(const Image &from) {
    Image to((from.width + 1) / 2, (from.height + 1) / 2);
    std::uint32_t *out = to.pixels.data();
    for (int y = 0; y < from.height; y += 2) {
        const std::uint32_t *a = from.pixels.data() + static_cast<std::ptrdiff_t>(y) * from.width;
        const std::uint32_t *b = y + 1 < from.height ? a + from.width : a;
        for (int x = 0; x < from.width; x += 2) {
            int next = x + 1 < from.width ? x + 1 : x;
            *out++ = join((spread(a[x]) + spread(a[next]) + spread(b[x]) + spread(b[next])) * 64);
        }
    }
    return to;
}

const Image &Picture::level(int halved) const {
    halved = std::min(halved, data_->levels - 1);
    if (halved <= 0) return data_->image;
    std::call_once(data_->made, [&] {
        for (int i = 1; i < data_->levels; i++) data_->smaller.push_back(halve(i == 1 ? data_->image : data_->smaller.back()));
    });
    return data_->smaller[static_cast<std::size_t>(halved - 1)];
}

} // namespace gesso

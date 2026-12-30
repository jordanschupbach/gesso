#include "window/shared.h"
#include <atomic>
#ifdef __linux__
#include <algorithm>
#include <poll.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>
#endif

namespace gesso::window {

std::uint64_t new_source_id() {
    static std::atomic<std::uint64_t> last = 0;
    return ++last;
}

#ifdef __linux__

SharedImage::~SharedImage() {
    for (std::size_t i = 0; i < planes.size(); i++) // several planes may be in one file
        if (std::none_of(planes.begin(), planes.begin() + static_cast<std::ptrdiff_t>(i), [&](const Plane &p) { return p.file == planes[i].file; }))
            close(planes[i].file);
}

std::uint64_t device_number(const char *file) {
    struct stat about;
    return file && stat(file, &about) == 0 ? about.st_rdev : 0;
}
std::uint64_t device_number(std::uint64_t major, std::uint64_t minor) {
    return makedev(static_cast<unsigned>(major), static_cast<unsigned>(minor));
}

void wait_until_unused(const SharedImage &image) {
    // The file counts as writable once everything that reads the image has finished.
    for (const SharedImage::Plane &plane : image.planes) {
        pollfd wait = {plane.file, POLLOUT, 0};
        poll(&wait, 1, 1000);
    }
}

#else

SharedImage::~SharedImage() = default;
std::uint64_t device_number(const char *) { return 0; }
std::uint64_t device_number(std::uint64_t, std::uint64_t) { return 0; }
void wait_until_unused(const SharedImage &) {}

#endif

} // namespace gesso::window

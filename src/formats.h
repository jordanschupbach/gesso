// The kinds of image files. Each function throws std::runtime_error if the file is damaged.
#pragma once
#include "gesso.h"
#include <cstdint>
#include <vector>

namespace gesso {

using Bytes = std::vector<std::uint8_t>;

bool is_png(const Bytes &file); // by how it begins
Image decode_png(const Bytes &file);
bool is_jpeg(const Bytes &file);
Image decode_jpeg(const Bytes &file);

} // namespace gesso

// Unpacks data in the format "deflate" (RFC 1951), which PNG files use.
#pragma once
#include <cstdint>
#include <vector>

namespace gesso {

// Returns the first size bytes of what was packed. Throws std::runtime_error if the data is
// damaged, or has less.
std::vector<std::uint8_t> inflate(const std::uint8_t *data, std::size_t length, std::size_t size);

} // namespace gesso

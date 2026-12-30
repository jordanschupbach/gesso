// Reads files.
#pragma once
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

namespace gesso {

inline std::vector<std::uint8_t> read_file(const std::string &file) {
    std::FILE *f = std::fopen(file.c_str(), "rb");
    if (!f) throw std::runtime_error("cannot read " + file);
    std::vector<std::uint8_t> bytes, part(1 << 16);
    while (std::size_t n = std::fread(part.data(), 1, part.size(), f)) bytes.insert(bytes.end(), part.begin(), part.begin() + static_cast<std::ptrdiff_t>(n));
    std::fclose(f);
    return bytes;
}

} // namespace gesso

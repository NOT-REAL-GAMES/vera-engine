#pragma once
#include <cstdint>
#include <span>
#include <string>

namespace engine::core {

// Write packed 0xAABBGGRR pixels (as returned by vera_read) to a binary PPM (P6) file.
// Throws std::runtime_error when the file cannot be opened.
void writePpm(const std::string &path, uint32_t width, uint32_t height, std::span<const uint32_t> pixels);

} // namespace engine::core

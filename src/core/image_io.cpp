#include "core/image_io.hpp"
#include <fstream>
#include <stdexcept>
#include <vector>

namespace engine::core {

void writePpm(const std::string &path, uint32_t width, uint32_t height, std::span<const uint32_t> pixels) {
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs)
        throw std::runtime_error("Cannot open output file: " + path);
    ofs << "P6\n" << width << " " << height << "\n255\n";
    std::vector<uint8_t> rgb(pixels.size() * 3);
    for (size_t i = 0; i < pixels.size(); ++i) {
        const uint32_t p = pixels[i];
        rgb[i * 3 + 0] = uint8_t(p & 0xffu);
        rgb[i * 3 + 1] = uint8_t((p >> 8) & 0xffu);
        rgb[i * 3 + 2] = uint8_t((p >> 16) & 0xffu);
    }
    ofs.write(reinterpret_cast<const char *>(rgb.data()), std::streamsize(rgb.size()));
}

} // namespace engine::core

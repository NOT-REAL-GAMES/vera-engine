#pragma once
#include <vulkan/vulkan.h>
#include <stdexcept>
#include <string>

namespace engine::core {

// Throws std::runtime_error naming the failed operation when a Vulkan call does not succeed.
inline void checkVk(VkResult r, const char *op) {
    if (r != VK_SUCCESS)
        throw std::runtime_error(std::string(op) + " failed with VkResult " + std::to_string(r));
}

} // namespace engine::core

#pragma once
#include <SDL3/SDL.h>
#include <vera/vera.hpp>
#include <array>
#include <cstdint>
#include <vector>

namespace engine::core {

// Presentation surface + swapchain for a window, created on the Vulkan device Vera owns.
// Vera renders into the acquired image; an overlay pass may draw on top before present.
class Swapchain {
  public:
    Swapchain(SDL_Window *window, const VeraBackend &gpu, uint32_t fallbackWidth, uint32_t fallbackHeight);
    ~Swapchain();
    Swapchain(const Swapchain &) = delete;
    Swapchain &operator=(const Swapchain &) = delete;

    VkFormat format() const noexcept { return format_.format; }
    VkExtent2D extent() const noexcept { return extent_; }
    uint32_t minImageCount() const noexcept { return minImageCount_; }
    uint32_t imageCount() const noexcept { return uint32_t(images_.size()); }
    VkImage image(uint32_t i) const noexcept { return images_[i]; }
    VkImageView view(uint32_t i) const noexcept { return views_[i]; }

    // Semaphore signalled when the image acquired for this in-flight slot is ready.
    VkSemaphore acquireSemaphore(uint32_t slot) const noexcept { return acquireSem_[slot]; }
    // Semaphore the last pass drawing into image i must signal before present.
    VkSemaphore presentSemaphore(uint32_t i) const noexcept { return presentSem_[i]; }

    // Acquire the next image for an in-flight slot. Returns false when the swapchain is out of date.
    bool acquire(uint32_t slot, uint32_t &imageIndex);
    // Present image i once its present semaphore is signalled.
    void present(uint32_t imageIndex);

  private:
    VeraBackend gpu_{};
    VkSurfaceKHR surface_{};
    VkSwapchainKHR swapchain_{};
    VkSurfaceFormatKHR format_{};
    VkExtent2D extent_{};
    uint32_t minImageCount_ = 0;
    std::vector<VkImage> images_;
    std::vector<VkImageView> views_;
    std::array<VkSemaphore, VERA_IN_FLIGHT> acquireSem_{};
    std::vector<VkSemaphore> presentSem_;
};

} // namespace engine::core

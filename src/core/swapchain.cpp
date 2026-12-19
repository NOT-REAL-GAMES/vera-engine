#include "core/swapchain.hpp"
#include "core/vk_check.hpp"
#include <SDL3/SDL_vulkan.h>
#include <algorithm>
#include <stdexcept>
#include <string>

namespace engine::core {

Swapchain::Swapchain(SDL_Window *window, const VeraBackend &gpu, uint32_t fallbackWidth, uint32_t fallbackHeight)
    : gpu_(gpu) {
    if (!SDL_Vulkan_CreateSurface(window, gpu_.instance, nullptr, &surface_))
        throw std::runtime_error(std::string("SDL_Vulkan_CreateSurface failed: ") + SDL_GetError());

    VkSurfaceCapabilitiesKHR caps{};
    checkVk(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu_.physical, surface_, &caps), "surface caps");
    uint32_t fmtCount = 0;
    checkVk(vkGetPhysicalDeviceSurfaceFormatsKHR(gpu_.physical, surface_, &fmtCount, nullptr), "surface formats");
    std::vector<VkSurfaceFormatKHR> fmts(fmtCount);
    checkVk(vkGetPhysicalDeviceSurfaceFormatsKHR(gpu_.physical, surface_, &fmtCount, fmts.data()), "surface formats");
    format_ = fmts[0];
    for (const auto &f : fmts) {
        if (f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) {
            format_ = f;
            break;
        }
    }

    uint32_t pmCount = 0;
    checkVk(vkGetPhysicalDeviceSurfacePresentModesKHR(gpu_.physical, surface_, &pmCount, nullptr), "present modes");
    std::vector<VkPresentModeKHR> pms(pmCount);
    checkVk(vkGetPhysicalDeviceSurfacePresentModesKHR(gpu_.physical, surface_, &pmCount, pms.data()), "present modes");
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    for (auto pm : pms) {
        if (pm == VK_PRESENT_MODE_MAILBOX_KHR) {
            presentMode = pm;
            break;
        }
    }

    extent_ = {fallbackWidth, fallbackHeight};
    if (caps.currentExtent.width != UINT32_MAX)
        extent_ = caps.currentExtent;
    minImageCount_ = caps.minImageCount;
    uint32_t imgCount = std::max(caps.minImageCount + 1u, uint32_t(VERA_IN_FLIGHT));
    if (caps.maxImageCount > 0)
        imgCount = std::min(imgCount, caps.maxImageCount);

    VkSwapchainCreateInfoKHR sci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    sci.surface = surface_;
    sci.minImageCount = imgCount;
    sci.imageFormat = format_.format;
    sci.imageColorSpace = format_.colorSpace;
    sci.imageExtent = extent_;
    sci.imageArrayLayers = 1;
    sci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    sci.preTransform = caps.currentTransform;
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    sci.presentMode = presentMode;
    sci.clipped = VK_TRUE;
    checkVk(vkCreateSwapchainKHR(gpu_.device, &sci, nullptr, &swapchain_), "create swapchain");

    uint32_t scCount = 0;
    checkVk(vkGetSwapchainImagesKHR(gpu_.device, swapchain_, &scCount, nullptr), "get swapchain images");
    images_.resize(scCount);
    checkVk(vkGetSwapchainImagesKHR(gpu_.device, swapchain_, &scCount, images_.data()), "get swapchain images");
    views_.resize(scCount);
    for (uint32_t i = 0; i < scCount; ++i) {
        VkImageViewCreateInfo iv{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        iv.image = images_[i];
        iv.viewType = VK_IMAGE_VIEW_TYPE_2D;
        iv.format = format_.format;
        iv.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        checkVk(vkCreateImageView(gpu_.device, &iv, nullptr, &views_[i]), "create swapchain view");
    }

    presentSem_.resize(scCount);
    VkSemaphoreCreateInfo semInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (auto &s : acquireSem_) checkVk(vkCreateSemaphore(gpu_.device, &semInfo, nullptr, &s), "create acquire sem");
    for (auto &s : presentSem_) checkVk(vkCreateSemaphore(gpu_.device, &semInfo, nullptr, &s), "create present sem");
}

Swapchain::~Swapchain() {
    if (gpu_.device) {
        vkDeviceWaitIdle(gpu_.device);
        for (auto s : acquireSem_) if (s) vkDestroySemaphore(gpu_.device, s, nullptr);
        for (auto s : presentSem_) if (s) vkDestroySemaphore(gpu_.device, s, nullptr);
        for (auto v : views_) if (v) vkDestroyImageView(gpu_.device, v, nullptr);
        if (swapchain_) vkDestroySwapchainKHR(gpu_.device, swapchain_, nullptr);
    }
    if (surface_) vkDestroySurfaceKHR(gpu_.instance, surface_, nullptr);
}

bool Swapchain::acquire(uint32_t slot, uint32_t &imageIndex) {
    VkResult acq = vkAcquireNextImageKHR(gpu_.device, swapchain_, UINT64_MAX, acquireSem_[slot], VK_NULL_HANDLE,
                                         &imageIndex);
    if (acq == VK_ERROR_OUT_OF_DATE_KHR)
        return false;
    if (acq != VK_SUBOPTIMAL_KHR)
        checkVk(acq, "acquire swapchain image");
    return true;
}

void Swapchain::present(uint32_t imageIndex) {
    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &presentSem_[imageIndex];
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain_;
    pi.pImageIndices = &imageIndex;
    VkResult pres = vkQueuePresentKHR(gpu_.queue, &pi);
    if (pres != VK_SUCCESS && pres != VK_SUBOPTIMAL_KHR && pres != VK_ERROR_OUT_OF_DATE_KHR)
        checkVk(pres, "present");
}

} // namespace engine::core

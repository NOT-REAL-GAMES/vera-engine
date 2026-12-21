#pragma once
#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>
#include <vera/vera.hpp>
#include <array>
#include <stdexcept>
#include <string>

namespace engine::core {

// Dear ImGui drawn as a final pass over the swapchain image Vera rendered into.
class ImGuiOverlay {
    VkDevice device_{};
    VkQueue queue_{};
    VkCommandPool pool_{};
    std::array<VkCommandBuffer, VERA_IN_FLIGHT> cmds_{};
    std::array<VkFence, VERA_IN_FLIGHT> fences_{};
    std::array<VkSemaphore, VERA_IN_FLIGHT> ready_{};
    bool initialized_ = false;
    SDL_Gamepad *navigationPad_ = nullptr;

    static void checkVk(VkResult r, const char *op) {
        if (r != VK_SUCCESS)
            throw std::runtime_error(std::string("ImGui ") + op + " failed with VkResult " + std::to_string(r));
    }

  public:
    ImGuiOverlay() = default;
    ~ImGuiOverlay() { shutdown(); }
    ImGuiOverlay(const ImGuiOverlay &) = delete;
    ImGuiOverlay &operator=(const ImGuiOverlay &) = delete;

    bool initialized() const noexcept { return initialized_; }

    void init(SDL_Window *window, const VeraBackend &gpu, VkFormat swapchainFormat,
              uint32_t minImageCount, uint32_t imageCount) {
        shutdown();
        device_ = gpu.device;
        queue_ = gpu.queue;

        VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        poolInfo.queueFamilyIndex = gpu.family;
        checkVk(vkCreateCommandPool(device_, &poolInfo, nullptr, &pool_), "create command pool");

        VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        alloc.commandPool = pool_;
        alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        alloc.commandBufferCount = VERA_IN_FLIGHT;
        checkVk(vkAllocateCommandBuffers(device_, &alloc, cmds_.data()), "allocate command buffers");

        VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VkSemaphoreCreateInfo semInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        for (uint32_t i = 0; i < VERA_IN_FLIGHT; ++i) {
            checkVk(vkCreateFence(device_, &fenceInfo, nullptr, &fences_[i]), "create fence");
            checkVk(vkCreateSemaphore(device_, &semInfo, nullptr, &ready_[i]), "create semaphore");
        }

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO &io = ImGui::GetIO();
        io.IniFilename = nullptr;
        ImGui::StyleColorsDark();
        ImGuiStyle &style = ImGui::GetStyle();
        style.WindowRounding = 6.0f;
        style.FrameRounding = 4.0f;
        style.WindowBorderSize = 1.0f;
        style.Colors[ImGuiCol_WindowBg] = ImVec4(0.07f, 0.08f, 0.10f, 0.90f);

        if (!ImGui_ImplSDL3_InitForVulkan(window))
            throw std::runtime_error("ImGui_ImplSDL3_InitForVulkan failed");
        // SceneGamepads owns the handles. Don't let ImGui open the camera pad too.
        ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, nullptr, 0);
        navigationPad_ = nullptr;

        VkPipelineRenderingCreateInfoKHR renderingInfo{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR};
        renderingInfo.colorAttachmentCount = 1;
        renderingInfo.pColorAttachmentFormats = &swapchainFormat;

        ImGui_ImplVulkan_InitInfo initInfo{};
        initInfo.ApiVersion = VK_API_VERSION_1_3;
        initInfo.Instance = gpu.instance;
        initInfo.PhysicalDevice = gpu.physical;
        initInfo.Device = gpu.device;
        initInfo.QueueFamily = gpu.family;
        initInfo.Queue = gpu.queue;
        initInfo.DescriptorPoolSize = 16;
        initInfo.MinImageCount = minImageCount;
        initInfo.ImageCount = imageCount;
        initInfo.UseDynamicRendering = true;
        initInfo.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
        initInfo.PipelineInfoMain.PipelineRenderingCreateInfo = renderingInfo;
        if (!ImGui_ImplVulkan_Init(&initInfo))
            throw std::runtime_error("ImGui_ImplVulkan_Init failed");

        initialized_ = true;
    }

    void shutdown() noexcept {
        if (!initialized_)
            return;
        if (device_)
            vkDeviceWaitIdle(device_);
        ImGui_ImplVulkan_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
        for (uint32_t i = 0; i < VERA_IN_FLIGHT; ++i) {
            if (ready_[i]) vkDestroySemaphore(device_, ready_[i], nullptr);
            if (fences_[i]) vkDestroyFence(device_, fences_[i], nullptr);
            ready_[i] = VK_NULL_HANDLE;
            fences_[i] = VK_NULL_HANDLE;
        }
        if (pool_) {
            vkDestroyCommandPool(device_, pool_, nullptr);
            pool_ = VK_NULL_HANDLE;
        }
        device_ = VK_NULL_HANDLE;
        queue_ = VK_NULL_HANDLE;
        initialized_ = false;
    }

    void processEvent(const SDL_Event &e) {
        if (initialized_)
            ImGui_ImplSDL3_ProcessEvent(&e);
    }

    void beginFrame(SDL_Gamepad *editorPad) {
        if (navigationPad_ != editorPad) {
            navigationPad_ = editorPad;
            ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, &navigationPad_, editorPad ? 1 : 0);
            auto &io = ImGui::GetIO();
            if (editorPad)
                io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
            else
                io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
        }
        ImGui_ImplVulkan_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
    }

    void endFrame() {
        ImGui::Render();
    }

    bool wantCaptureMouse() const noexcept { return initialized_ && ImGui::GetIO().WantCaptureMouse; }
    bool wantCaptureKeyboard() const noexcept { return initialized_ && ImGui::GetIO().WantCaptureKeyboard; }
    VkSemaphore readySemaphore(uint32_t slot) const noexcept { return ready_[slot]; }

    void submit(uint32_t slot, VkImage swapchainImage, VkImageView swapchainView, VkExtent2D extent,
                VkSemaphore signalPresent) {
        checkVk(vkWaitForFences(device_, 1, &fences_[slot], VK_TRUE, UINT64_MAX), "wait fence");
        checkVk(vkResetFences(device_, 1, &fences_[slot]), "reset fence");

        VkCommandBuffer cmd = cmds_[slot];
        checkVk(vkResetCommandBuffer(cmd, 0), "reset command buffer");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        checkVk(vkBeginCommandBuffer(cmd, &begin), "begin command buffer");

        VkRenderingAttachmentInfo colorAttachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        colorAttachment.imageView = swapchainView;
        colorAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

        VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea = {{0, 0}, extent};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &colorAttachment;

        vkCmdBeginRendering(cmd, &rendering);
        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cmd);
        vkCmdEndRendering(cmd);

        VkImageMemoryBarrier2 toPresent{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        toPresent.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        toPresent.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        toPresent.dstStageMask = VK_PIPELINE_STAGE_2_NONE;
        toPresent.dstAccessMask = 0;
        toPresent.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        toPresent.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        toPresent.image = swapchainImage;
        toPresent.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

        VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dep.imageMemoryBarrierCount = 1;
        dep.pImageMemoryBarriers = &toPresent;
        vkCmdPipelineBarrier2(cmd, &dep);

        checkVk(vkEndCommandBuffer(cmd), "end command buffer");

        VkSemaphoreSubmitInfo waitInfo{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        waitInfo.semaphore = ready_[slot];
        waitInfo.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

        VkCommandBufferSubmitInfo cmdInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        cmdInfo.commandBuffer = cmd;

        VkSemaphoreSubmitInfo sigInfo{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        sigInfo.semaphore = signalPresent;
        sigInfo.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

        VkSubmitInfo2 sub{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        sub.waitSemaphoreInfoCount = 1;
        sub.pWaitSemaphoreInfos = &waitInfo;
        sub.commandBufferInfoCount = 1;
        sub.pCommandBufferInfos = &cmdInfo;
        sub.signalSemaphoreInfoCount = 1;
        sub.pSignalSemaphoreInfos = &sigInfo;
        checkVk(vkQueueSubmit2(queue_, 1, &sub, fences_[slot]), "submit overlay");
    }
};

} // namespace engine::core

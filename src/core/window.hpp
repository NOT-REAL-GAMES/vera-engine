#pragma once
#include <SDL3/SDL.h>
#include <cstdint>
#include <string>

namespace engine::core {

// Owns SDL video init and one Vulkan-capable window. Knows nothing about what is rendered into it.
class Window {
  public:
    Window(const std::string &title, uint32_t width, uint32_t height);
    ~Window();
    Window(const Window &) = delete;
    Window &operator=(const Window &) = delete;

    SDL_Window *handle() const noexcept { return window_; }
    // Vulkan instance extensions SDL needs for presenting to this window (owned by SDL).
    const char *const *instanceExtensions() const noexcept { return exts_; }
    uint32_t instanceExtensionCount() const noexcept { return extCount_; }
    // Drawable size in pixels (may differ from the requested size on high-DPI displays).
    uint32_t pixelWidth() const noexcept { return pixW_; }
    uint32_t pixelHeight() const noexcept { return pixH_; }

    void setTitle(const std::string &title) noexcept { SDL_SetWindowTitle(window_, title.c_str()); }
    void setRelativeMouse(bool on) noexcept { SDL_SetWindowRelativeMouseMode(window_, on); }

  private:
    SDL_Window *window_ = nullptr;
    const char *const *exts_ = nullptr;
    uint32_t extCount_ = 0;
    uint32_t pixW_ = 0, pixH_ = 0;
};

} // namespace engine::core

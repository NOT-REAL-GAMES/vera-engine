#include "core/window.hpp"
#include <SDL3/SDL_vulkan.h>
#include <stdexcept>

namespace engine::core {

Window::Window(const std::string &title, uint32_t width, uint32_t height) {
    if (!SDL_Init(SDL_INIT_VIDEO))
        throw std::runtime_error(std::string("SDL_Init failed: ") + SDL_GetError());

    window_ = SDL_CreateWindow(title.c_str(), int(width), int(height),
                               SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window_) {
        const std::string err = SDL_GetError();
        SDL_Quit();
        throw std::runtime_error("SDL_CreateWindow failed: " + err);
    }

    exts_ = SDL_Vulkan_GetInstanceExtensions(&extCount_);
    if (!exts_) {
        const std::string err = SDL_GetError();
        SDL_DestroyWindow(window_);
        SDL_Quit();
        throw std::runtime_error("SDL_Vulkan_GetInstanceExtensions failed: " + err);
    }

    int w = int(width), h = int(height);
    SDL_GetWindowSizeInPixels(window_, &w, &h);
    pixW_ = uint32_t(w);
    pixH_ = uint32_t(h);
}

Window::~Window() {
    if (window_)
        SDL_DestroyWindow(window_);
    SDL_Quit();
}

} // namespace engine::core

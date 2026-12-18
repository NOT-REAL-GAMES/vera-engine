#include "editor/node_editor.hpp"
#include "editor/vk_overlay.hpp"
#include "graph/biome_compiler.hpp"
#include "graph/biome_graph.hpp"
#include "graph/biome_json.hpp"
#include "graph/project_config.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <glm/glm.hpp>
#include <vera/vera.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
using namespace engine::graph;
using namespace engine::editor;

void checkVk(VkResult r, const char *op) {
    if (r != VK_SUCCESS)
        throw std::runtime_error(std::string(op) + " failed with VkResult " + std::to_string(r));
}

bool parseVec3(const char *s, float out[3]) {
    return std::sscanf(s, "%f,%f,%f", &out[0], &out[1], &out[2]) == 3;
}

bool parseVec3d(const char *s, double out[3]) {
    return std::sscanf(s, "%lf,%lf,%lf", &out[0], &out[1], &out[2]) == 3;
}

struct CliOptions {
    uint32_t width = 1600;
    uint32_t height = 900;
    uint32_t gpu = 0;
    uint64_t seed = 1337;
    uint32_t rt = 0;
    bool sparseRt = false;
    uint32_t scalePercent = 100;
    uint32_t temporal = 0;
    std::string presetName = "alpine";
    bool presetExplicit = false;
    std::string graphFile;
    std::string projectDir;
    bool exportPreset = false;
    std::string exportPresetName;
    std::string exportOut;
    // Headless render mode
    bool headless = false;
    std::string headlessTarget;
    std::string headlessOut;
    bool hasCustomEye = false;
    double eye[3]{0.0, 52.0, 120.0};
    double target[3]{0.0, 18.0, -120.0};
    bool hasPaletteTint = false;
    float paletteTint[3]{1.0f, 1.0f, 1.0f};
};

CliOptions parseCli(int argc, char **argv) {
    CliOptions o{};
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto need = [&](int n) {
            if (i + n >= argc)
                throw std::runtime_error("Missing value for " + a);
        };
        if (a == "--width") { need(1); o.width = uint32_t(std::stoul(argv[++i])); }
        else if (a == "--height") { need(1); o.height = uint32_t(std::stoul(argv[++i])); }
        else if (a == "--gpu") { need(1); o.gpu = uint32_t(std::stoul(argv[++i])); }
        else if (a == "--seed") { need(1); o.seed = std::stoull(argv[++i]); }
        else if (a == "--rt") { need(1); o.rt = uint32_t(std::stoul(argv[++i])); }
        else if (a == "--sparse-rt") { o.sparseRt = true; o.rt = 1; }
        else if (a == "--scale") { need(1); o.scalePercent = uint32_t(std::stoul(argv[++i])); }
        else if (a == "--temporal") { need(1); o.temporal = uint32_t(std::stoul(argv[++i])); }
        else if (a == "--preset") { need(1); o.presetName = argv[++i]; o.presetExplicit = true; }
        else if (a == "--project") { need(1); o.projectDir = argv[++i]; }
        else if (a == "--export-preset") {
            need(2);
            o.exportPreset = true;
            o.exportPresetName = argv[++i];
            o.exportOut = argv[++i];
        }
        else if (a == "--graph") { need(1); o.graphFile = argv[++i]; }
        else if (a == "--eye") { need(1); o.hasCustomEye = parseVec3d(argv[++i], o.eye); }
        else if (a == "--target") { need(1); parseVec3d(argv[++i], o.target); }
        else if (a == "--palette-tint") { need(1); o.hasPaletteTint = parseVec3(argv[++i], o.paletteTint); }
        else if (a == "--headless-render") {
            need(2);
            o.headless = true;
            o.headlessTarget = argv[++i];
            o.headlessOut = argv[++i];
        } else if (a == "--help" || a == "-h") {
            std::printf(
                "Vera Standalone Voxel Engine & Biome Node Graph Editor\n"
                "Usage: vera-engine [options]\n"
                "  --width N --height N         Window or render resolution (default 1600x900)\n"
                "  --gpu N                      Vulkan GPU index (default 0)\n"
                "  --preset NAME                alpine | redrock | archipelago | emerald | continents\n"
                "  --graph FILE.json            Load a saved biome node graph JSON\n"
                "  --project DIR                Load game project DIR/project.json (biomes, palettes, worlds)\n"
                "                               Startup priority: --graph > --preset > project default_biome > alpine\n"
                "  --export-preset PRESET OUT.json  Write a built-in preset graph to a JSON file and exit\n"
                "  --seed N                     World seed (default 1337)\n"
                "  --rt 0|1                     Enable ray tracing (default 0)\n"
                "  --sparse-rt                  Enable sparse RT + temporal KRU\n"
                "  --scale N --temporal 0..4    Resolution scale & KRU mode\n"
                "  --headless-render TARGET OUT.ppm [--eye x,y,z --target x,y,z]\n"
                "                               TARGET = preset name | graph .json | 'project' (--project default biome)\n"
                "                               Render a single frame headlessly to PPM\n");
            std::exit(0);
        }
    }
    return o;
}

BiomeGraph loadInitialGraph(const std::string &spec, uint64_t seed);

struct LoadedProject {
    bool active = false;
    ProjectConfig cfg;
};

LoadedProject loadProjectFromCli(const CliOptions &o) {
    LoadedProject lp;
    if (o.projectDir.empty())
        return lp;
    std::string err;
    if (!loadProjectConfig(o.projectDir, lp.cfg, &err))
        throw std::runtime_error(err);
    lp.active = true;
    return lp;
}

// Startup graph selection: --graph > --preset (explicit) > project default_biome > alpine.
BiomeGraph selectStartupGraph(const CliOptions &o, const LoadedProject &lp, std::string &sourceOut) {
    if (!o.graphFile.empty()) {
        sourceOut = o.graphFile;
        return loadInitialGraph(o.graphFile, o.seed);
    }
    if (o.presetExplicit || !lp.active) {
        sourceOut = "preset:" + o.presetName;
        if (!presetFromString(o.presetName))
            throw std::runtime_error("Unknown preset '" + o.presetName + "'");
        return loadInitialGraph(o.presetName, o.seed);
    }
    const std::filesystem::path def = lp.cfg.defaultBiomePath();
    std::error_code ec;
    if (!def.empty() && std::filesystem::is_regular_file(def, ec)) {
        sourceOut = def.string();
        return loadInitialGraph(def.string(), o.seed);
    }
    if (!def.empty())
        std::fprintf(stderr, "vera-engine: project default_biome '%s' not found; falling back to alpine preset\n",
                     def.string().c_str());
    sourceOut = "preset:alpine";
    return makePreset(PresetId::AlpinePeaks, o.seed);
}

int runExportPreset(const CliOptions &o) {
    auto p = presetFromString(o.exportPresetName);
    if (!p)
        throw std::runtime_error("--export-preset: unknown preset '" + o.exportPresetName + "'");
    BiomeGraph g = makePreset(*p, o.seed);
    std::filesystem::path out(o.exportOut);
    std::error_code ec;
    if (out.has_parent_path())
        std::filesystem::create_directories(out.parent_path(), ec);
    std::string err;
    if (!saveBiomeGraphFile(o.exportOut, g, &err))
        throw std::runtime_error("--export-preset: " + err);
    std::printf("export-preset: preset='%s' name='%s' nodes=%zu links=%zu out='%s'\n", o.exportPresetName.c_str(),
                g.name.c_str(), g.nodes.size(), g.links.size(), o.exportOut.c_str());
    return 0;
}

std::string fileStemForGraph(const BiomeGraph &g) {
    std::string stem;
    for (char c : g.name)
        stem.push_back(std::isalnum(static_cast<unsigned char>(c)) ? char(std::tolower(static_cast<unsigned char>(c))) : '_');
    while (!stem.empty() && stem.back() == '_') stem.pop_back();
    return (stem.empty() ? std::string("biome") : stem) + ".json";
}

BiomeGraph loadInitialGraph(const std::string &spec, uint64_t seed) {
    if (auto p = presetFromString(spec))
        return makePreset(*p, seed);
    BiomeGraph g;
    std::string err;
    if (loadBiomeGraphFile(spec, g, &err))
        return g;
    throw std::runtime_error("Unknown preset or unreadable graph file '" + spec + "': " + err);
}

int runHeadless(const CliOptions &o, const LoadedProject &lp) {
    std::string target = o.headlessTarget;
    if (target == "project") {
        if (!lp.active)
            throw std::runtime_error("--headless-render project requires --project <dir>");
        const std::filesystem::path def = lp.cfg.defaultBiomePath();
        std::error_code ec;
        if (def.empty() || !std::filesystem::is_regular_file(def, ec))
            throw std::runtime_error("--headless-render project: project default_biome not found ('" + def.string() + "')");
        target = def.string();
    } else if (lp.active && !presetFromString(target) && !std::filesystem::exists(target)) {
        // Allow project-relative graph paths, e.g. biomes/merun_highlands.json
        const std::filesystem::path rel = lp.cfg.projectDir / target;
        if (std::filesystem::exists(rel))
            target = rel.string();
    }
    BiomeGraph g = loadInitialGraph(target, o.seed);
    auto compiled = compileBiomeGraph(g, 1);
    if (!compiled || !compiled->valid)
        throw std::runtime_error("Failed to compile biome graph: " + (compiled ? compiled->error : "null"));

    VeraConfig cfg = vera_default_config();
    cfg.width = o.width;
    cfg.height = o.height;
    cfg.gpu = o.gpu;
    std::string sceneStr = "voxels:" + std::to_string(o.seed);
    cfg.scene = sceneStr.c_str();
    cfg.flags = VERA_DEFERRED | VERA_DAYLIGHT | VERA_RESIDENT;
    if (o.rt)
        cfg.flags |= VERA_ENABLE_RT;
    cfg.scale_percent = o.scalePercent;
    cfg.temporal = o.temporal;

    vera::Renderer renderer(cfg);
    VeraVoxelGenerator gen = compiled->asVeraGenerator();
    renderer.setVoxelGenerator(&gen);
    if (o.hasPaletteTint) {
        auto pal = g.palette;
        for (auto &m : pal) {
            m.base_color[0] *= o.paletteTint[0];
            m.base_color[1] *= o.paletteTint[1];
            m.base_color[2] *= o.paletteTint[2];
        }
        renderer.setVoxelPalette(pal);
    } else if (g.useCustomPalette) {
        renderer.setVoxelPalette(g.palette);
    }

    VeraFrame f = vera_default_frame();
    f.work = VERA_WORLD;
    f.effects = o.rt ? 15u : 0u;
    f.capture = 1;
    f.camera_cut = 1;
    f.manual_camera = 1;
    f.has_camera64 = 1;
    if (o.hasCustomEye) {
        for (int i = 0; i < 3; ++i) {
            f.eye64[i] = o.eye[i];
            f.target64[i] = o.target[i];
            f.eye[i] = float(o.eye[i]);
            f.target[i] = float(o.target[i]);
        }
    } else {
        // Position camera cleanly above terrain at (0, 120) looking toward (0, -240)
        double gh = double(std::max(compiled->evalHeightOnly(0.0f, 120.0f), compiled->defaultWaterLevel));
        f.eye64[0] = 0.0;
        f.eye64[1] = gh + 32.0;
        f.eye64[2] = 120.0;
        f.target64[0] = 0.0;
        f.target64[1] = gh + 6.0;
        f.target64[2] = -260.0;
        for (int i = 0; i < 3; ++i) {
            f.eye[i] = float(f.eye64[i]);
            f.target[i] = float(f.target64[i]);
        }
    }

    VeraTicket ticket = renderer.render(f);
    VeraMetrics m = renderer.wait(ticket.value);

    const size_t count = size_t(cfg.width) * cfg.height;
    std::vector<uint32_t> pixels(count);
    std::vector<float> depth(count);
    if (!vera_read(renderer.get(), ticket.value, pixels.data(), depth.data(), count))
        throw std::runtime_error(std::string("vera_read failed: ") + vera_error());

    uint32_t nanDepth = 0, hits = 0;
    for (float d : depth) {
        if (!std::isfinite(d)) ++nanDepth;
        else if (d < 0.9999f) ++hits;
    }

    std::ofstream ofs(o.headlessOut, std::ios::binary);
    if (!ofs)
        throw std::runtime_error("Cannot open output file: " + o.headlessOut);
    ofs << "P6\n" << cfg.width << " " << cfg.height << "\n255\n";
    std::vector<uint8_t> rgb(count * 3);
    for (size_t i = 0; i < count; ++i) {
        uint32_t p = pixels[i];
        rgb[i * 3 + 0] = uint8_t(p & 0xffu);
        rgb[i * 3 + 1] = uint8_t((p >> 8) & 0xffu);
        rgb[i * 3 + 2] = uint8_t((p >> 16) & 0xffu);
    }
    ofs.write(reinterpret_cast<const char *>(rgb.data()), std::streamsize(rgb.size()));
    std::printf("headless-render: preset='%s' %ux%u hits=%u/%zu nanDepth=%u gpu=%.2fms out='%s'\n",
                g.name.c_str(), cfg.width, cfg.height, hits, count, nanDepth, m.gpu_ms, o.headlessOut.c_str());
    return (nanDepth == 0 && hits > count / 20) ? 0 : 1;
}

int runInteractive(const CliOptions &o, const LoadedProject &lp) {
    if (!SDL_Init(SDL_INIT_VIDEO))
        throw std::runtime_error(std::string("SDL_Init failed: ") + SDL_GetError());

    const std::string windowTitle = lp.active ? (lp.cfg.name + " — Vera Engine Live Biome Node Graph Editor")
                                              : std::string("Vera Engine — Live Biome Node Graph Editor");
    SDL_Window *window = SDL_CreateWindow(windowTitle.c_str(),
                                          int(o.width), int(o.height),
                                          SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window) {
        SDL_Quit();
        throw std::runtime_error(std::string("SDL_CreateWindow failed: ") + SDL_GetError());
    }

    uint32_t extCount = 0;
    const char *const *exts = SDL_Vulkan_GetInstanceExtensions(&extCount);
    if (!exts) {
        SDL_DestroyWindow(window);
        SDL_Quit();
        throw std::runtime_error(std::string("SDL_Vulkan_GetInstanceExtensions failed: ") + SDL_GetError());
    }

    int pixW = int(o.width), pixH = int(o.height);
    SDL_GetWindowSizeInPixels(window, &pixW, &pixH);

    VeraConfig cfg = vera_default_config();
    cfg.width = uint32_t(pixW);
    cfg.height = uint32_t(pixH);
    cfg.gpu = o.gpu;
    cfg.instance_extensions = exts;
    cfg.instance_extension_count = extCount;
    std::string sceneStr = "voxels:" + std::to_string(o.seed);
    cfg.scene = sceneStr.c_str();
    cfg.flags = VERA_PRESENT | VERA_DEFERRED | VERA_DAYLIGHT | VERA_RESIDENT;
    if (o.rt)
        cfg.flags |= VERA_ENABLE_RT;
    if (o.sparseRt) {
        cfg.flags |= VERA_SPARSE_RT | VERA_SPARSE_2X4;
        if (o.temporal == 0) cfg.temporal = 2;
    } else {
        cfg.temporal = o.temporal;
    }
    cfg.scale_percent = o.scalePercent;

    vera::Renderer renderer(cfg);
    VeraBackend gpu = renderer.backend();

    VkSurfaceKHR surface{};
    if (!SDL_Vulkan_CreateSurface(window, gpu.instance, nullptr, &surface))
        throw std::runtime_error(std::string("SDL_Vulkan_CreateSurface failed: ") + SDL_GetError());

    VkSurfaceCapabilitiesKHR caps{};
    checkVk(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu.physical, surface, &caps), "surface caps");
    uint32_t fmtCount = 0;
    checkVk(vkGetPhysicalDeviceSurfaceFormatsKHR(gpu.physical, surface, &fmtCount, nullptr), "surface formats");
    std::vector<VkSurfaceFormatKHR> fmts(fmtCount);
    checkVk(vkGetPhysicalDeviceSurfaceFormatsKHR(gpu.physical, surface, &fmtCount, fmts.data()), "surface formats");
    VkSurfaceFormatKHR chosenFmt = fmts[0];
    for (const auto &f : fmts) {
        if (f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) {
            chosenFmt = f;
            break;
        }
    }

    uint32_t pmCount = 0;
    checkVk(vkGetPhysicalDeviceSurfacePresentModesKHR(gpu.physical, surface, &pmCount, nullptr), "present modes");
    std::vector<VkPresentModeKHR> pms(pmCount);
    checkVk(vkGetPhysicalDeviceSurfacePresentModesKHR(gpu.physical, surface, &pmCount, pms.data()), "present modes");
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    for (auto pm : pms) {
        if (pm == VK_PRESENT_MODE_MAILBOX_KHR) {
            presentMode = pm;
            break;
        }
    }

    VkExtent2D extent{cfg.width, cfg.height};
    if (caps.currentExtent.width != UINT32_MAX)
        extent = caps.currentExtent;
    uint32_t imgCount = std::max(caps.minImageCount + 1u, VERA_IN_FLIGHT);
    if (caps.maxImageCount > 0)
        imgCount = std::min(imgCount, caps.maxImageCount);

    VkSwapchainCreateInfoKHR sci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    sci.surface = surface;
    sci.minImageCount = imgCount;
    sci.imageFormat = chosenFmt.format;
    sci.imageColorSpace = chosenFmt.colorSpace;
    sci.imageExtent = extent;
    sci.imageArrayLayers = 1;
    sci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    sci.preTransform = caps.currentTransform;
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    sci.presentMode = presentMode;
    sci.clipped = VK_TRUE;

    VkSwapchainKHR swapchain{};
    checkVk(vkCreateSwapchainKHR(gpu.device, &sci, nullptr, &swapchain), "create swapchain");
    uint32_t scCount = 0;
    checkVk(vkGetSwapchainImagesKHR(gpu.device, swapchain, &scCount, nullptr), "get swapchain images");
    std::vector<VkImage> scImages(scCount);
    checkVk(vkGetSwapchainImagesKHR(gpu.device, swapchain, &scCount, scImages.data()), "get swapchain images");
    std::vector<VkImageView> scViews(scCount);
    for (uint32_t i = 0; i < scCount; ++i) {
        VkImageViewCreateInfo iv{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        iv.image = scImages[i];
        iv.viewType = VK_IMAGE_VIEW_TYPE_2D;
        iv.format = chosenFmt.format;
        iv.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        checkVk(vkCreateImageView(gpu.device, &iv, nullptr, &scViews[i]), "create swapchain view");
    }

    std::array<VkSemaphore, VERA_IN_FLIGHT> acquireSem{};
    std::vector<VkSemaphore> presentSem(scCount);
    VkSemaphoreCreateInfo semInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (auto &s : acquireSem) checkVk(vkCreateSemaphore(gpu.device, &semInfo, nullptr, &s), "create acquire sem");
    for (auto &s : presentSem) checkVk(vkCreateSemaphore(gpu.device, &semInfo, nullptr, &s), "create present sem");

    VkImGuiOverlay overlay;
    overlay.init(window, gpu, chosenFmt.format, caps.minImageCount, scCount);

    // Initialize Biome Node Graph Editor & push initial generator to Vera
    BiomeNodeEditor editor;
    std::string startupSource;
    editor.setGraph(selectStartupGraph(o, lp, startupSource));
    if (lp.active) {
        editor.setProject(lp.cfg);
        std::filesystem::path src(startupSource);
        std::error_code ec;
        if (src.extension() == ".json") {
            std::filesystem::path rel =
                std::filesystem::absolute(src, ec).lexically_normal().lexically_relative(lp.cfg.biomesPath());
            editor.setProjectBiomeFile(rel.empty() ? src.filename().string() : rel.string());
        } else {
            editor.setProjectBiomeFile(fileStemForGraph(editor.graph()));
        }
        std::printf("vera-engine: project '%s' at %s (startup graph: %s)\n", lp.cfg.name.c_str(),
                    lp.cfg.projectDir.string().c_str(), startupSource.c_str());
    }

    // Keep the currently active compiled snapshot alive while Vera worker threads reference it
    std::shared_ptr<const CompiledBiomeGraph> activeCompiled = editor.compiled();
    auto pushPalette = [&](const BiomeGraph &bg) {
        if (bg.useCustomPalette)
            renderer.setVoxelPalette(bg.palette);
        else
            renderer.setVoxelPalette({});
    };
    {
        VeraVoxelGenerator gen = activeCompiled->asVeraGenerator();
        renderer.setVoxelGenerator(&gen);
        pushPalette(editor.graph());
    }

    // Camera state (64-bit world position for floating-origin rendering)
    double startGround = double(std::max(activeCompiled->evalHeightOnly(0.0f, 110.0f), activeCompiled->defaultWaterLevel));
    glm::dvec3 camPos{0.0, startGround + 28.0, 110.0};
    double camYaw = 0.0;   // 0 = looking along -Z
    double camPitch = -0.18;
    bool flyMode = false;
    bool skipNextMouseMotion = false;
    bool pendingRebuild = false;
    auto lastEditTime = Clock::now();
    auto lastFrameTime = Clock::now();
    auto startTime = lastFrameTime;

    std::array<uint64_t, VERA_IN_FLIGHT> pendingTicket{};
    uint32_t slot = 0;
    double smoothFps = 60.0;
    double lastGpuMs = 0.0;
    bool running = true;

    while (running) {
        auto now = Clock::now();
        float dt = std::clamp(std::chrono::duration<float>(now - lastFrameTime).count(), 0.0005f, 0.1f);
        lastFrameTime = now;
        smoothFps = smoothFps * 0.92 + (1.0 / double(dt)) * 0.08;

        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            overlay.processEvent(e);
            if (e.type == SDL_EVENT_QUIT) {
                running = false;
            } else if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
                if (e.key.key == SDLK_ESCAPE) {
                    if (flyMode) {
                        flyMode = false;
                        SDL_SetWindowRelativeMouseMode(window, false);
                    } else {
                        running = false;
                    }
                } else if (e.key.key == SDLK_TAB) {
                    flyMode = !flyMode;
                    SDL_SetWindowRelativeMouseMode(window, flyMode);
                    if (flyMode) skipNextMouseMotion = true;
                } else if (e.key.key == SDLK_G && !overlay.wantCaptureKeyboard()) {
                    editor.open = !editor.open;
                } else if (e.key.key == SDLK_P && !overlay.wantCaptureKeyboard()) {
                    editor.showPalettePanel = !editor.showPalettePanel;
                } else if (e.key.key == SDLK_F8) {
                    editor.showRtPanel = !editor.showRtPanel;
                }
            } else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_RIGHT) {
                if (!overlay.wantCaptureMouse()) {
                    flyMode = !flyMode;
                    SDL_SetWindowRelativeMouseMode(window, flyMode);
                    if (flyMode) skipNextMouseMotion = true;
                }
            } else if (e.type == SDL_EVENT_MOUSE_MOTION && flyMode) {
                if (skipNextMouseMotion) {
                    skipNextMouseMotion = false;
                } else {
                    camYaw += double(e.motion.xrel) * 0.0028;
                    camPitch = std::clamp(camPitch - double(e.motion.yrel) * 0.0028, -1.48, 1.48);
                }
            }
        }

        // Smooth WASD/QE/Shift fly camera
        if (flyMode || !overlay.wantCaptureKeyboard()) {
            const bool *keys = SDL_GetKeyboardState(nullptr);
            glm::dvec3 fwd{std::sin(camYaw) * std::cos(camPitch), std::sin(camPitch), -std::cos(camYaw) * std::cos(camPitch)};
            glm::dvec3 right = glm::normalize(glm::cross(fwd, glm::dvec3(0.0, 1.0, 0.0)));
            double speed = (keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT]) ? 120.0 : 32.0;
            double step = speed * double(dt);
            if (keys[SDL_SCANCODE_W]) camPos += fwd * step;
            if (keys[SDL_SCANCODE_S]) camPos -= fwd * step;
            if (keys[SDL_SCANCODE_D]) camPos += right * step;
            if (keys[SDL_SCANCODE_A]) camPos -= right * step;
            if (keys[SDL_SCANCODE_E] || keys[SDL_SCANCODE_SPACE]) camPos.y += step;
            if (keys[SDL_SCANCODE_Q] || keys[SDL_SCANCODE_LCTRL]) camPos.y -= step;
        }

        // Build ImGui frame
        overlay.beginFrame();
        EditorTelemetry tel{};
        tel.fps = smoothFps;
        tel.gpuMs = lastGpuMs;
        tel.camX = camPos.x;
        tel.camY = camPos.y;
        tel.camZ = camPos.z;
        tel.camYaw = float(camYaw);
        tel.flyMode = flyMode;
        tel.rtEnabled = (o.rt != 0);
        tel.width = extent.width;
        tel.height = extent.height;
        EditorResult edRes = editor.draw(tel);
        overlay.endFrame();

        if (edRes.rtQualityChanged && o.rt)
            renderer.setRTQuality(editor.rtQuality);

        if (edRes.graphChanged) {
            editor.recompile(float(camPos.x), float(camPos.z));
            pendingRebuild = true;
            lastEditTime = now;
            if (edRes.immediateRebuild) {
                auto nextCompiled = editor.compiled();
                if (nextCompiled && nextCompiled->valid) {
                    VeraVoxelGenerator gen = nextCompiled->asVeraGenerator();
                    renderer.setVoxelGenerator(&gen); // drains Vera workers before swap!
                    activeCompiled = std::move(nextCompiled);
                }
                pendingRebuild = false;
            }
        } else if (pendingRebuild && std::chrono::duration<double, std::milli>(now - lastEditTime).count() >= 90.0) {
            auto nextCompiled = editor.compiled();
            if (nextCompiled && nextCompiled->valid) {
                VeraVoxelGenerator gen = nextCompiled->asVeraGenerator();
                renderer.setVoxelGenerator(&gen);
                activeCompiled = std::move(nextCompiled);
            }
            pendingRebuild = false;
        }

        // Wait on previous frame in this slot
        if (pendingTicket[slot]) {
            VeraMetrics m = renderer.wait(pendingTicket[slot]);
            lastGpuMs = m.gpu_ms;
            pendingTicket[slot] = 0;
        }

        uint32_t imgIdx = 0;
        VkResult acq = vkAcquireNextImageKHR(gpu.device, swapchain, UINT64_MAX, acquireSem[slot], VK_NULL_HANDLE, &imgIdx);
        if (acq == VK_ERROR_OUT_OF_DATE_KHR)
            continue;
        checkVk(acq, "acquire swapchain image");

        glm::dvec3 fwd{std::sin(camYaw) * std::cos(camPitch), std::sin(camPitch), -std::cos(camYaw) * std::cos(camPitch)};
        glm::dvec3 tgt = camPos + fwd * 50.0;

        VeraFrame f = vera_default_frame();
        f.work = VERA_WORLD;
        f.effects = o.rt ? 15u : 0u;
        f.seconds = std::chrono::duration<float>(now - startTime).count();
        f.manual_camera = 1;
        f.has_camera64 = 1;
        f.eye64[0] = camPos.x; f.eye64[1] = camPos.y; f.eye64[2] = camPos.z;
        f.target64[0] = tgt.x; f.target64[1] = tgt.y; f.target64[2] = tgt.z;
        f.eye[0] = float(camPos.x); f.eye[1] = float(camPos.y); f.eye[2] = float(camPos.z);
        f.target[0] = float(tgt.x); f.target[1] = float(tgt.y); f.target[2] = float(tgt.z);
        f.destination = scImages[imgIdx];
        f.initial_layout = VK_IMAGE_LAYOUT_UNDEFINED;
        f.final_layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        f.wait_binary = acquireSem[slot];
        f.signal_binary = overlay.readySemaphore(slot);

        VeraTicket ticket = renderer.render(f);
        pendingTicket[slot] = ticket.value;

        overlay.submit(slot, scImages[imgIdx], scViews[imgIdx], extent, presentSem[imgIdx]);

        VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &presentSem[imgIdx];
        pi.swapchainCount = 1;
        pi.pSwapchains = &swapchain;
        pi.pImageIndices = &imgIdx;
        VkResult pres = vkQueuePresentKHR(gpu.queue, &pi);
        if (pres != VK_SUCCESS && pres != VK_SUBOPTIMAL_KHR && pres != VK_ERROR_OUT_OF_DATE_KHR)
            checkVk(pres, "present");

        slot = (slot + 1u) % VERA_IN_FLIGHT;
    }

    // Drain Vera before releasing compiled graph & Vulkan resources
    vkDeviceWaitIdle(gpu.device);
    renderer.setVoxelGenerator(nullptr);
    overlay.shutdown();
    for (auto s : acquireSem) vkDestroySemaphore(gpu.device, s, nullptr);
    for (auto s : presentSem) vkDestroySemaphore(gpu.device, s, nullptr);
    for (auto v : scViews) vkDestroyImageView(gpu.device, v, nullptr);
    vkDestroySwapchainKHR(gpu.device, swapchain, nullptr);
    vkDestroySurfaceKHR(gpu.instance, surface, nullptr);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    try {
        CliOptions o = parseCli(argc, argv);
        if (o.exportPreset)
            return runExportPreset(o);
        LoadedProject lp = loadProjectFromCli(o);
        if (o.headless)
            return runHeadless(o, lp);
        return runInteractive(o, lp);
    } catch (const std::exception &e) {
        std::fprintf(stderr, "vera-engine ERROR: %s\n", e.what());
        return 1;
    }
}

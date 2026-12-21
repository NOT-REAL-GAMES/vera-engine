#include "core/app.hpp"
#include "core/empty_scene.hpp"
#include "core/gamepad.hpp"
#include "core/image_io.hpp"
#include "core/import_profile.hpp"
#include "core/imgui_overlay.hpp"
#include "core/swapchain.hpp"
#include "core/window.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

namespace engine::core {
namespace {
using Clock = std::chrono::steady_clock;

bool configureWorld(RendererSetup &setup, const AppOptions &o) {
    const bool empty = supplyEmptyScene(setup);
    auto &cfg = setup.config;
    if (cfg.scene) cfg.flags |= VERA_LIVE_ASSETS;
    if (cfg.scene && o.rt && o.sparseRt) {
        cfg.flags |= VERA_SPARSE_RT | VERA_SPARSE_2X4;
        if (!cfg.temporal) cfg.temporal = 2;
    }
    return empty;
}

vera::Renderer createRenderer(const RendererSetup &s) {
    if (s.sceneCache.empty() && s.camera.empty())
        return vera::Renderer(s.config);
    return vera::Renderer(s.config, s.sceneCache.empty() ? nullptr : s.sceneCache.c_str(),
                          s.camera.empty() ? nullptr : s.camera.c_str());
}

// Creates the renderer, first with the optional flags and, if the scene refuses them,
// again without. When ray tracing is only on by default (allowRtFallback) and the
// renderer still cannot start, it is created once more without ray tracing.
// On return setup.config.flags holds the flags that were used.
vera::Renderer makeRenderer(RendererSetup &setup, bool allowRtFallback) {
    const uint32_t extra = setup.optionalFlags & ~setup.config.flags;
    if (extra) {
        RendererSetup with = setup;
        with.config.flags |= extra;
        try {
            vera::Renderer r = createRenderer(with);
            setup.config.flags = with.config.flags;
            return r;
        } catch (const std::exception &e) {
            std::fprintf(stderr, "vera-engine: optional renderer features unavailable for this scene (%s)\n", e.what());
        }
    }
    if (allowRtFallback && (setup.config.flags & VERA_ENABLE_RT)) {
        try {
            return createRenderer(setup);
        } catch (const std::exception &e) {
            std::fprintf(stderr, "vera-engine: ray tracing unavailable, starting without it (%s)\n", e.what());
            setup.config.flags &= ~uint32_t(VERA_ENABLE_RT | VERA_SPARSE_RT | VERA_SPARSE_2X4 | VERA_POINT_LIGHTS);
        }
    }
    return createRenderer(setup);
}

bool parseVec3d(const char *s, double out[3]) {
    return std::sscanf(s, "%lf,%lf,%lf", &out[0], &out[1], &out[2]) == 3;
}
} // namespace

void Application::printHelp() const {
    std::printf(
        "Vera Engine\n"
        "Usage: vera-engine [options]\n"
        "  --width N --height N         Window or render resolution (default 1600x900)\n"
        "  --gpu N                      Vulkan GPU index (default 0)\n"
        "  --project DIR                Load game project DIR/project.json\n"
        "  --seed N                     World seed (default 1337)\n"
        "  --rt 0|1                     Ray tracing (default 1; falls back to 0 when the GPU or scene cannot)\n"
        "  --sparse-rt                  Use adaptive 2x4 sparse RT + temporal KRU (default)\n"
        "  --no-sparse-rt               Use full-rate lighting\n"
        "  --scale N --temporal 0..4    Resolution scale & KRU mode\n"
        "  --frames N                   Quit after N interactive frames (smoke tests)\n"
        "  --headless-render TARGET OUT.ppm [--eye x,y,z --target x,y,z]\n"
        "                               Render a single frame headlessly to PPM\n"
        "\nController / Steam Deck\n"
        "  Left stick moves, right stick looks, LT/RT descend/ascend, hold L3 to boost\n"
        "  D-pad up/down changes speed, View hides/shows panels, Menu navigates panels\n");
    for (const Module *m : modules_) {
        const std::string h = m->helpText();
        if (!h.empty())
            std::printf("\n%s module:\n%s", m->name(), h.c_str());
    }
}

bool Application::parseCli(int argc, char **argv) {
    AppOptions &o = options_;
    ArgCursor c{argc, argv, 1};
    for (; c.index < argc; ++c.index) {
        const std::string a = c.current();
        if (a == "--width") o.width = uint32_t(std::stoul(c.next()));
        else if (a == "--height") o.height = uint32_t(std::stoul(c.next()));
        else if (a == "--gpu") o.gpu = uint32_t(std::stoul(c.next()));
        else if (a == "--seed") o.seed = std::stoull(c.next());
        else if (a == "--rt") { o.rt = uint32_t(std::stoul(c.next())); o.rtExplicit = true; }
        else if (a == "--sparse-rt") { o.sparseRt = true; o.rt = 1; o.rtExplicit = true; }
        else if (a == "--no-sparse-rt") o.sparseRt = false;
        else if (a == "--scale") o.scalePercent = uint32_t(std::stoul(c.next()));
        else if (a == "--temporal") o.temporal = uint32_t(std::stoul(c.next()));
        else if (a == "--project") o.projectDir = c.next();
        else if (a == "--frames") o.maxFrames = std::stoull(c.next());
        else if (a == "--eye") o.hasCustomEye = parseVec3d(c.next(), o.eye);
        else if (a == "--target") parseVec3d(c.next(), o.target);
        else if (a == "--headless-render") {
            c.need(2);
            o.headless = true;
            o.headlessTarget = c.next();
            o.headlessOut = c.next();
        } else if (a == "--help" || a == "-h") {
            printHelp();
            return false;
        } else {
            for (Module *m : modules_)
                if (m->parseArg(c))
                    break;
        }
    }
    return true;
}

int Application::run(int argc, char **argv) {
    if (!parseCli(argc, argv))
        return 0;
    for (Module *m : modules_)
        if (auto rc = m->runCommand(options_))
            return *rc;
    if (!options_.projectDir.empty()) {
        std::string err;
        if (!loadProjectConfig(options_.projectDir, project_, &err))
            throw std::runtime_error(err);
        hasProject_ = true;
        // A manifest with a "modules" list switches off the modules it leaves out,
        // and must not name one this build does not have.
        if (project_.hasModuleList) {
            for (const std::string &want : project_.modules) {
                bool built = false;
                for (const Module *m : modules_)
                    built = built || want == m->name();
                if (!built)
                    throw std::runtime_error("project.json: module '" + want + "' is not part of this engine build");
            }
            std::erase_if(modules_, [&](const Module *m) { return !project_.usesModule(m->name()); });
        }
    }
    if (options_.headless)
        return runHeadless();
    // A full scene switch (not an in-place re-compose) ends the interactive session and
    // starts a new one with the chosen scene. In-place reloads stay inside runInteractive.
    int rc = 0;
    do {
        restart_ = false;
        rc = runInteractive();
    } while (restart_ && rc == 0);
    return rc;
}

void Application::stopModules(AppContext &ctx) {
    ctx.imports.stop(ctx);
    for (auto it = modules_.rbegin(); it != modules_.rend(); ++it)
        (*it)->stop(ctx);
}

int Application::runHeadless() {
    const AppOptions &o = options_;
    const ProjectConfig *project = hasProject_ ? &project_ : nullptr;

    RendererSetup setup;
    setup.config = vera_default_config();
    VeraConfig &cfg = setup.config;
    cfg.width = o.width;
    cfg.height = o.height;
    cfg.gpu = o.gpu;
    cfg.flags = VERA_DEFERRED | VERA_DAYLIGHT | VERA_RESIDENT;
    if (o.rt)
        cfg.flags |= VERA_ENABLE_RT;
    cfg.scale_percent = o.scalePercent;
    cfg.temporal = o.temporal;
    setup.sceneOverride = sceneOverride_;
    for (Module *m : modules_)
        m->chooseScene(o, project, setup);
    for (Module *m : modules_)
        m->configure(o, project, setup);

    const bool empty = configureWorld(setup, o);
    vera::Renderer renderer = makeRenderer(setup, !o.rtExplicit);
    options_.rt = (cfg.flags & VERA_ENABLE_RT) ? 1u : 0u;
    FlyCamera camera;
    AppContext ctx{.options = o, .project = project, .renderer = renderer, .camera = camera};
    ctx.headless = true;
    ctx.rendererFlags = cfg.flags;
    ctx.sceneSpec = cfg.scene ? cfg.scene : "";
    ctx.headlessEye = {o.eye[0], o.eye[1], o.eye[2]};
    ctx.headlessTarget = {o.target[0], o.target[1], o.target[2]};
    ctx.extent = {cfg.width, cfg.height};
    if (empty) startEmptyScene(ctx);
    for (Module *m : modules_)
        m->start(ctx);

    ctx.imports.finishHeadless(ctx);
    VeraFrame f = vera_default_frame();
    if (cfg.scene)
        f.work = VERA_WORLD;
    f.effects = o.rt ? 15u : 0u;
    if (cfg.flags & VERA_SPARSE_RT) f.budget_ms = 16.67f;
    f.capture = 1;
    f.camera_cut = 1;
    f.manual_camera = 1;
    f.has_camera64 = 1;
    for (int i = 0; i < 3; ++i) {
        f.eye64[i] = ctx.headlessEye[i];
        f.target64[i] = ctx.headlessTarget[i];
        f.eye[i] = float(f.eye64[i]);
        f.target[i] = float(f.target64[i]);
    }
    for (Module *m : modules_)
        m->prepareFrame(ctx, f);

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

    writePpm(o.headlessOut, cfg.width, cfg.height, pixels);
    std::printf("headless-render: preset='%s' %ux%u hits=%u/%zu nanDepth=%u gpu=%.2fms out='%s'\n",
                ctx.label.c_str(), cfg.width, cfg.height, hits, count, nanDepth, m.gpu_ms, o.headlessOut.c_str());
    stopModules(ctx);
    return (nanDepth == 0 && hits > 0 && double(hits) > double(count) * ctx.headlessMinHitFraction) ? 0 : 1;
}

int Application::runInteractive() {
    const AppOptions &o = options_;
    const ProjectConfig *project = hasProject_ ? &project_ : nullptr;

    std::string title = project ? project->name + " — Vera Engine" : std::string("Vera Engine");
    Window window(title, o.width, o.height);
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
        SDL_LogWarn(SDL_LOG_CATEGORY_INPUT, "Gamepads unavailable: %s", SDL_GetError());
    SceneGamepads gamepads;
    double gamepadNoticeUntil = 0.0;

    RendererSetup setup;
    setup.config = vera_default_config();
    VeraConfig &cfg = setup.config;
    cfg.width = window.pixelWidth();
    cfg.height = window.pixelHeight();
    cfg.gpu = o.gpu;
    cfg.instance_extensions = window.instanceExtensions();
    cfg.instance_extension_count = window.instanceExtensionCount();
    cfg.flags = VERA_PRESENT | VERA_DEFERRED | VERA_DAYLIGHT | VERA_RESIDENT;
    if (o.rt)
        cfg.flags |= VERA_ENABLE_RT;
    cfg.temporal = o.temporal;
    cfg.scale_percent = o.scalePercent;
    setup.sceneOverride = sceneOverride_;
    for (Module *m : modules_)
        m->chooseScene(o, project, setup);
    for (Module *m : modules_)
        m->configure(o, project, setup);

    const bool empty = configureWorld(setup, o);
    vera::Renderer renderer = makeRenderer(setup, !o.rtExplicit);
    options_.rt = (cfg.flags & VERA_ENABLE_RT) ? 1u : 0u;
    VeraBackend gpu = renderer.backend();

    Swapchain swapchain(window.handle(), gpu, cfg.width, cfg.height);
    ImGuiOverlay overlay;
    overlay.init(window.handle(), gpu, swapchain.format(), swapchain.minImageCount(), swapchain.imageCount());

    FlyCamera camera;
    if (cameraSpeed_ > 0.0)
        camera.speed = cameraSpeed_;
    double speedNoticeUntil = 0.0;
    AppContext ctx{.options = o, .project = project, .renderer = renderer, .camera = camera};
    ctx.overlay = &overlay;
    ctx.rendererFlags = cfg.flags;
    ctx.sceneSpec = cfg.scene ? cfg.scene : "";
    ctx.extent = swapchain.extent();
    if (empty) startEmptyScene(ctx);
    for (Module *m : modules_)
        m->start(ctx);
    for (const Module *m : modules_) {
        const std::string sub = m->windowSubtitle();
        if (!sub.empty())
            title += " — " + sub;
    }
    window.setTitle(title);

    ImportProfile profiler;
    const uint64_t profileStart = profiler.enabled ? SDL_GetTicksNS() : 0;
    if (profiler.enabled)
        std::printf("vera-engine: renderer=%p device=%p flags=%u modules_started=%zu\n",
                    static_cast<void *>(renderer.get()), static_cast<void *>(gpu.device), cfg.flags, modules_.size());
    std::string lastTitle = title;
    bool skipNextMouseMotion = false;
    auto lastFrameTime = Clock::now();
    const auto startTime = lastFrameTime;
    std::array<uint64_t, VERA_IN_FLIGHT> pendingTicket{};
    uint32_t slot = 0;
    ctx.fps = 60.0;
    bool running = true;
    uint64_t frameCount = 0;
    double gpuMsSum = 0.0;
    uint64_t gpuMsCount = 0;

    bool relativeMouse = false;
    auto setFlyMode = [&](bool on) {
        relativeMouse = on;
        ctx.flyMode = on;
        window.setRelativeMouse(on);
        if (on) skipNextMouseMotion = true;
    };

    auto focused = [&] { return SDL_GetKeyboardFocus() == window.handle(); };
    auto cameraInputEnabled = [&] {
        return focused() && (ctx.flyMode || (!ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive()));
    };

    while (running) {
        const auto now = Clock::now();
        const float dt = std::clamp(std::chrono::duration<float>(now - lastFrameTime).count(), 0.0005f, 0.1f);
        lastFrameTime = now;
        ctx.dt = double(dt);
        ctx.seconds = std::chrono::duration<double>(now - startTime).count();
        ctx.fps = ctx.fps * 0.92 + (1.0 / double(dt)) * 0.08;

        auto *activeImport = ctx.imports.queue.active();
        ctx.imports.tick(ctx);
        if (relativeMouse != ctx.flyMode) setFlyMode(ctx.flyMode);
        if (!activeImport) activeImport = ctx.imports.queue.active();
        const uint64_t attempt = activeImport ? activeImport->attempt : 0;
        uint64_t inputTime = 0;
        const auto displayTitle = ctx.imports.baseHidden() ? "Vera Engine — " + ctx.label : title;
        if (displayTitle != lastTitle) {
            window.setTitle(displayTitle);
            lastTitle = displayTitle;
        }
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (profiler.enabled && !inputTime && e.common.timestamp >= profileStart &&
                (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_MOUSE_MOTION ||
                 e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_WHEEL ||
                 e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION || e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN))
                inputTime = e.common.timestamp;
            overlay.processEvent(e);
            gamepads.deviceEvent(e);
            if (e.type == SDL_EVENT_GAMEPAD_ADDED) {
                if (auto *pad = SDL_GetGamepadFromID(e.gdevice.which)) {
                    const char *name = SDL_GetGamepadName(pad);
                    std::printf("vera-engine: gamepad connected: %s\n", name ? name : "unknown");
                    gamepadNoticeUntil = ctx.seconds + 5.0;
                }
            } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                if (gamepads.modeButton(e, focused())) {
                    if (gamepads.editorPad() && ctx.flyMode) setFlyMode(false);
                    gamepadNoticeUntil = ctx.seconds + 3.0;
                } else if (int steps = gamepads.speedStep(e, cameraInputEnabled())) {
                    camera.adjustSpeed(steps);
                    speedNoticeUntil = ctx.seconds + 1.5;
                }
            } else if (e.type == SDL_EVENT_QUIT) {
                running = false;
            } else if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_ESCAPE) {
                if (ctx.flyMode)
                    setFlyMode(false);
                else if (gamepads.panelsHidden() || gamepads.editorPad())
                    gamepads.resetMode();
                else
                    running = false;
            } else if (e.type == SDL_EVENT_DROP_FILE) {
                gamepads.resetMode();
            } else if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_TAB) {
                setFlyMode(!ctx.flyMode);
            } else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_RIGHT) {
                if (!overlay.wantCaptureMouse())
                    setFlyMode(!ctx.flyMode);
            } else if (e.type == SDL_EVENT_MOUSE_WHEEL && (ctx.flyMode || !overlay.wantCaptureMouse())) {
                // Scroll wheel: fly speed, unless a panel under the pointer wants the wheel.
                if (e.wheel.y != 0.0f) {
                    camera.adjustSpeed(double(e.wheel.y));
                    speedNoticeUntil = ctx.seconds + 1.5;
                }
            } else if (e.type == SDL_EVENT_MOUSE_MOTION && ctx.flyMode) {
                if (skipNextMouseMotion)
                    skipNextMouseMotion = false;
                else
                    camera.look(double(e.motion.xrel), double(e.motion.yrel));
            }
            for (Module *m : modules_)
                m->onEvent(e, ctx);
        }

        // Smooth WASD/QE/Shift fly camera
        if (ctx.flyMode || !overlay.wantCaptureKeyboard()) {
            const bool *keys = SDL_GetKeyboardState(nullptr);
            FlyCamera::MoveInput in;
            in.forward = keys[SDL_SCANCODE_W];
            in.back = keys[SDL_SCANCODE_S];
            in.right = keys[SDL_SCANCODE_D];
            in.left = keys[SDL_SCANCODE_A];
            in.up = keys[SDL_SCANCODE_E] || keys[SDL_SCANCODE_SPACE];
            in.down = keys[SDL_SCANCODE_Q] || keys[SDL_SCANCODE_LCTRL];
            in.fast = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];
            camera.move(in, double(dt));
        }

        overlay.beginFrame(focused() ? gamepads.editorPad() : nullptr);
        ctx.panelsHidden = gamepads.panelsHidden();
        ctx.controllerFlying = gamepads.step(camera, ctx.dt, cameraInputEnabled());
        ctx.rendererCamera = false;
        for (Module *m : modules_)
            m->update(ctx);
        auto notice = [&](const char *text) {
            const ImVec2 size = ImGui::CalcTextSize(text);
            const ImVec2 pos((float(ctx.extent.width) - size.x) * 0.5f, float(ctx.extent.height) - size.y - 28.0f);
            ImDrawList *dl = ImGui::GetForegroundDrawList();
            dl->AddRectFilled(ImVec2(pos.x - 10.0f, pos.y - 6.0f), ImVec2(pos.x + size.x + 10.0f, pos.y + size.y + 6.0f),
                              IM_COL32(0, 0, 0, 170), 6.0f);
            dl->AddText(pos, IM_COL32(255, 255, 255, 255), text);
        };
        if (ctx.seconds < speedNoticeUntil) {
            char text[64];
            std::snprintf(text, sizeof(text), "Camera speed %.*f m/s", camera.speed < 10.0 ? 2 : 0, camera.speed);
            notice(text);
        } else if (gamepads.editorPad()) {
            notice("Panels    D-pad Navigate    A Select    B Back    Menu Camera");
        } else if (!ctx.panelsHidden && gamepads.connected() && ctx.seconds < gamepadNoticeUntil) {
            notice("LS Move   RS Look   LT/RT Down/Up   L3 Boost   D-pad Speed\n"
                   "View Hide panels    Menu Navigate panels");
        }
        overlay.endFrame();
        if (relativeMouse != ctx.flyMode) setFlyMode(ctx.flyMode);

        if (ctx.sceneChangeRequested) {
            ctx.sceneChangeRequested = false;
            const std::string &req = ctx.requestedScene;
            if (profiler.enabled) std::printf("vera-engine: whole scene change requested '%s'\n", req.c_str());
            // A composed mesh scene is rebuilt in place at the same path. Reload it on the
            // live renderer instead of tearing the window, swapchain and device down. A
            // different scene (or closing one) still restarts the session as before.
            if (!req.empty() && req == ctx.sceneSpec) {
                try {
                    ctx.renderer.setScene(req.c_str());
                    // The scene's actors and per-scene module state changed with the pack.
                    stopModules(ctx);
                    for (Module *m : modules_)
                        m->start(ctx);
                    title = project ? project->name + " — Vera Engine" : std::string("Vera Engine");
                    for (const Module *m : modules_) {
                        const std::string sub = m->windowSubtitle();
                        if (!sub.empty())
                            title += " — " + sub;
                    }
                    window.setTitle(title);
                } catch (const std::exception &e) {
                    std::fprintf(stderr, "vera-engine: scene reload failed (%s)\n", e.what());
                }
                // vera_set_scene drained every in-flight frame, so the slots are free.
                pendingTicket.fill(0);
                slot = 0;
            } else {
                sceneOverride_ = req;
                restart_ = true;
                running = false;
            }
        }

        // Wait on previous frame in this slot
        if (pendingTicket[slot]) {
            VeraMetrics m = renderer.wait(pendingTicket[slot]);
            if (profiler.enabled) profiler.collected(slot, m);
            ctx.gpuMs = m.gpu_ms;
            // Average over the second half of a --frames run, once the renderer has settled.
            if (o.maxFrames && frameCount >= o.maxFrames / 2) {
                gpuMsSum += m.gpu_ms;
                ++gpuMsCount;
            }
            pendingTicket[slot] = 0;
        }

        uint32_t imgIdx = 0;
        if (!swapchain.acquire(slot, imgIdx))
            continue;

        auto submitFrame = [&] {
            const glm::dvec3 eye = camera.position;
            const glm::dvec3 tgt = camera.target();

            VeraFrame f = vera_default_frame();
            if (cfg.scene)
                f.work = VERA_WORLD;
            f.effects = o.rt ? 15u : 0u;
            if (cfg.flags & VERA_SPARSE_RT) f.budget_ms = 16.67f;
            f.seconds = float(ctx.seconds);
            f.manual_camera = 1;
            f.has_camera64 = 1;
            for (int i = 0; i < 3; ++i) {
                f.eye64[i] = eye[i];
                f.target64[i] = tgt[i];
                f.eye[i] = float(eye[i]);
                f.target[i] = float(tgt[i]);
            }
            f.destination = swapchain.image(imgIdx);
            f.initial_layout = VK_IMAGE_LAYOUT_UNDEFINED;
            f.final_layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            f.wait_binary = swapchain.acquireSemaphore(slot);
            f.signal_binary = overlay.readySemaphore(slot);
            for (Module *m : modules_)
                m->prepareFrame(ctx, f);

            return renderer.render(f);
        };
        VeraTicket ticket{};
        try {
            ticket = submitFrame();
        } catch (const std::exception &e) {
            // A new stage page can still fail when reserving GPU memory for
            // this slot. Recording failed before submission, so the acquired
            // image and its wait semaphore are still available for rollback.
            if (!ctx.imports.rejectFrame(ctx, e.what())) throw;
            ticket = submitFrame();
        }
        ctx.imports.frameSubmitted();
        pendingTicket[slot] = ticket.value;

        overlay.submit(slot, swapchain.image(imgIdx), swapchain.view(imgIdx), swapchain.extent(),
                       swapchain.presentSemaphore(imgIdx));
        const double inputMs = inputTime ? double(SDL_GetTicksNS() - inputTime) * 1e-6 : -1.;
        swapchain.present(imgIdx);
        if (profiler.enabled)
            profiler.submitted(slot, attempt, std::chrono::duration<double, std::milli>(Clock::now() - now).count(), inputMs);

        slot = (slot + 1u) % VERA_IN_FLIGHT;
        if (o.maxFrames && ++frameCount >= o.maxFrames)
            running = false;
    }
    if (o.maxFrames && gpuMsCount)
        std::printf("vera-engine: %llu frames, average GPU time %.2f ms\n", static_cast<unsigned long long>(frameCount),
                    gpuMsSum / double(gpuMsCount));

    // Drain Vera before modules release anything its worker threads may reference. The
    // overlay, swapchain, renderer and window then tear down in reverse declaration order.
    cameraSpeed_ = camera.speed;
    vkDeviceWaitIdle(gpu.device);
    if (profiler.enabled) {
        for (uint32_t i = 0; i < pendingTicket.size(); ++i)
            if (pendingTicket[i]) profiler.collected(i, renderer.wait(pendingTicket[i]));
        profiler.print();
    }
    stopModules(ctx);
    return 0;
}

} // namespace engine::core

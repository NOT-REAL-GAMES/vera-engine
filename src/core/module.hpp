#pragma once
#include "core/fly_camera.hpp"
#include "core/live_imports.hpp"
#include "core/project_config.hpp"
#include <SDL3/SDL.h>
#include <glm/glm.hpp>
#include <vera/vera.hpp>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace engine::core {

class ImGuiOverlay;

// Options every application built on the engine understands. Modules add their own
// flags through Module::parseArg.
struct AppOptions {
    uint32_t width = 1600;
    uint32_t height = 900;
    uint32_t gpu = 0;
    uint64_t seed = 1337;
    uint32_t rt = 1;         // ray tracing, on unless --rt 0
    bool rtExplicit = false; // --rt or --sparse-rt was given, so do not fall back
    bool sparseRt = true;
    uint32_t scalePercent = 100;
    uint32_t temporal = 0;
    std::string projectDir;
    uint64_t maxFrames = 0; // interactive mode: quit cleanly after this many frames (0 = run until closed)
    // Headless single-frame render
    bool headless = false;
    std::string headlessTarget; // what to render; interpreted by modules
    std::string headlessOut;
    bool hasCustomEye = false;
    double eye[3]{0.0, 52.0, 120.0};
    double target[3]{0.0, 18.0, -120.0};
};

// Command-line cursor handed to modules. A module that recognises args[index]
// consumes its values with next() and returns true.
struct ArgCursor {
    int argc = 0;
    char **argv = nullptr;
    int index = 0;

    std::string current() const { return argv[index]; }
    const char *next() {
        if (index + 1 >= argc)
            throw std::runtime_error("Missing value for " + current());
        return argv[++index];
    }
    // Throws unless n more values follow the current flag.
    void need(int n) const {
        if (index + n >= argc)
            throw std::runtime_error("Missing value for " + current());
    }
};

// How the renderer is created. Modules fill this in configure().
struct RendererSetup {
    VeraConfig config{};
    // Flags to add when the scene can take them. If the renderer refuses to start with
    // them, it is created again without. AppContext::rendererFlags tells which applied.
    uint32_t optionalFlags = 0;
    // Set when something other than the command line chose the mesh scene: the editor
    // switching scenes, or an import. Holds the scene file, or an empty string for
    // "no mesh scene". The scene module uses it in place of --scene and default_scene.
    std::optional<std::string> sceneOverride;
    // True when the command line named a mesh scene (--scene), which then wins over a
    // scene a module would otherwise build for itself in chooseScene.
    bool sceneFromCommandLine = false;
    bool requiresWorld = false; // modules that need live placements, even without a base scene
    // Only for streamed scenes (USD or a version 3 cache); leave empty otherwise.
    std::string sceneCache;
    std::string camera;
};

// Shared state the application hands to modules.
struct AppContext {
    const AppOptions &options;
    const ProjectConfig *project = nullptr; // null without --project
    vera::Renderer &renderer;
    FlyCamera &camera;
    ImGuiOverlay *overlay = nullptr; // null in headless mode
    bool headless = false;
    uint32_t rendererFlags = 0; // VeraFlags the renderer was actually created with

    // Short description of what is on screen, used in logs. Set by modules in start().
    std::string label = "scene";
    // Headless camera. Pre-filled from --eye/--target; modules may choose a better
    // default in start() when options.hasCustomEye is false.
    glm::dvec3 headlessEye{0.0};
    glm::dvec3 headlessTarget{0.0};

    // Headless renders fail (exit code 1) when fewer than this fraction of pixels hit
    // geometry. Modules raise it when an almost empty frame means something broke.
    double headlessMinHitFraction = 0.0;

    // Per-frame state (interactive mode)
    double dt = 0.0;
    double seconds = 0.0; // time since start, the clock Vera animates against
    double fps = 0.0;
    double gpuMs = 0.0;
    bool flyMode = false;
    bool panelsHidden = false; // hide editor UI without suspending module updates
    bool controllerFlying = false; // manual camera input this frame, independent of mouse capture
    // Set each frame by a module that renders from a camera of the renderer's own
    // (e.g. a scene's built-in route) instead of `camera`. Viewport overlays that
    // project with `camera` should hide while it is set.
    bool rendererCamera = false;
    VkExtent2D extent{};

    // The renderer's scene: a mesh scene file, "voxels:<seed>", or empty for none.
    std::string sceneSpec;
    // Ask the application to open another mesh scene, or with an empty path to close
    // the current one. Interactive only. If the path is the scene already open (a
    // composed scene rebuilt in place), the application reloads it on the live renderer
    // without restarting the window, swapchain or device. Any other path stops the
    // modules, makes a new renderer and starts them again. A scene change is applied
    // between frames.
    void requestScene(std::string path) {
        sceneChangeRequested = true;
        requestedScene = std::move(path);
    }
    bool sceneChangeRequested = false;
    std::string requestedScene;

    LiveImports imports{};
    void addModelToScene(std::string file) {
        imports.queue.enqueue({.source = std::move(file), .action = ImportAction::Add});
    }
};

// An optional engine feature (voxel worlds, biome graphs, mesh scenes, ...). The
// application calls these hooks in registration order, and stop() in reverse order.
// Every hook has a do-nothing default so a module implements only what it needs.
class Module {
  public:
    virtual ~Module() = default;
    virtual const char *name() const noexcept = 0;

    // Command line. Return true when the flag at the cursor belongs to this module.
    virtual bool parseArg(ArgCursor &) { return false; }
    virtual std::string helpText() const { return {}; }
    // One-shot commands that run instead of the renderer (e.g. file export).
    // Return an exit code to handle the invocation, or nullopt to continue.
    virtual std::optional<int> runCommand(const AppOptions &) { return std::nullopt; }

    // Text appended to the window title. Asked after start().
    virtual std::string windowSubtitle() const { return {}; }
    // Runs for every module before any configure(): the place to decide which scene
    // the renderer opens by setting setup.sceneOverride (unless it is already set).
    virtual void chooseScene(const AppOptions &, const ProjectConfig *, RendererSetup &) {}
    // Adjust how the renderer is created. Any strings a module points config fields
    // at must stay alive until stop(). Only one module may claim config.scene: a
    // module that finds it already set should stay inactive.
    virtual void configure(const AppOptions &, const ProjectConfig *, RendererSetup &) {}

    virtual void start(AppContext &) {}
    virtual void onEvent(const SDL_Event &, AppContext &) {}
    // Called once per frame inside the ImGui frame: update state and draw panels.
    virtual void update(AppContext &) {}
    virtual void prepareFrame(AppContext &, VeraFrame &) {}
    virtual void stop(AppContext &) {}
};

} // namespace engine::core

#pragma once
#include "core/module.hpp"
#include <string>
#include <vector>

namespace engine::scene {

// Mesh scenes: opens a Vera scene pack (.vera), glTF or OpenUSD stage with --scene
// and exposes its authored cameras and animated actors. Inactive without --scene.
//
// Vera has two kinds of scene. Streamed scenes (USD or a version 3 cache) carry
// authored cameras and streaming status. Packs carry actors and a built-in route camera.
class SceneModule final : public core::Module {
  public:
    const char *name() const noexcept override { return "scene"; }
    bool parseArg(core::ArgCursor &) override;
    std::string helpText() const override;
    std::string windowSubtitle() const override;
    void chooseScene(const core::AppOptions &, const core::ProjectConfig *, core::RendererSetup &) override;
    void configure(const core::AppOptions &, const core::ProjectConfig *, core::RendererSetup &) override;
    void start(core::AppContext &) override;
    void onEvent(const SDL_Event &, core::AppContext &) override;
    void update(core::AppContext &) override;
    void prepareFrame(core::AppContext &, VeraFrame &) override;

    bool active() const noexcept { return active_; }

  private:
    struct Actor {
        VeraActorInfo info{};
        bool visible = true;
        int clip = -1; // -1 = rest pose
        bool loop = true;
    };

    std::string cliScenePath_; // --scene
    std::string scenePath_;    // the scene in use: an editor choice, --scene, or default_scene
    std::string cameraName_;
    std::string cachePath_;
    bool active_ = false;
    bool streamed_ = false;   // has authored cameras and streaming status
    bool followRoute_ = false; // packs: use Vera's built-in route camera
    bool showPanel_ = true;
    std::vector<VeraCamera> cameras_;
    std::vector<Actor> actors_;

    void drawPanel(core::AppContext &);
};

} // namespace engine::scene

#pragma once
#include "core/asset_import.hpp"
#include "core/module.hpp"

#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace engine::assets {

// Brings model files into the editor. With a project open, an imported asset is
// stored in the project's assets folder as a Vera pack, so the project carries its
// own assets. Standalone imports keep a private cache near the source.
//
// The Assets panel (F4) imports files (typed path, Browse, or a file dropped on the
// window), lists the project's packs, opens one as the scene and marks one as the
// project's startup scene. Register this module before the scene module, so an
// import given on the command line can become the scene.
class AssetsModule final : public core::Module {
  public:
    const char *name() const noexcept override { return "assets"; }
    bool parseArg(core::ArgCursor &) override;
    std::string helpText() const override;
    void chooseScene(const core::AppOptions &, const core::ProjectConfig *, core::RendererSetup &) override;
    void start(core::AppContext &) override;
    void onEvent(const SDL_Event &, core::AppContext &) override;
    void update(core::AppContext &) override;

  private:
    std::string importArg_;       // --import
    bool importArgDone_ = false;
    bool showPanel_ = true;
    core::ImportAction afterImport_ = core::ImportAction::Add;
    uint64_t published_ = 0;
    std::filesystem::path startupImport_;
    char pathBuf_[1024] = {};
    std::string status_;
    bool statusIsError_ = false;
    std::string startupScene_;    // project default_scene, relative to the project
    bool startupSceneRead_ = false;
    std::vector<std::filesystem::path> packs_;
    std::vector<std::filesystem::path> models_;
    bool packsDirty_ = true;

    // Filled by the file dialog callback, which may run on another thread.
    std::mutex browseMutex_;
    std::string browsed_;
    bool browsePending_ = false;

    std::filesystem::path destinationFor(const core::ProjectConfig *, const std::filesystem::path &source) const;
    void beginImport(core::AppContext &, const std::string &source);
    void drawQueue(core::AppContext &);
    void drawPanel(core::AppContext &);
    static void onFilesChosen(void *self, const char *const *files, int filter);
};

} // namespace engine::assets

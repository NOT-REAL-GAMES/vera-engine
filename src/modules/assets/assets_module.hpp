#pragma once
#include "core/asset_import.hpp"
#include "core/module.hpp"

#include <filesystem>
#include <future>
#include <mutex>
#include <string>
#include <vector>

namespace engine::assets {

// Brings model files into the editor. With a project open, an imported asset is
// stored in the project's assets folder as a Vera pack, so the project carries its
// own assets. Without a project the pack is written next to the source file.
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
    void stop(core::AppContext &) override;

  private:
    std::string importArg_;       // --import
    bool importArgDone_ = false;
    bool showPanel_ = true;
    enum class AfterImport { AddToScene, OpenAlone, Nothing };
    AfterImport afterImport_ = AfterImport::AddToScene;
    bool jobKeepsSource_ = false; // the running job copies a model instead of converting it
    char pathBuf_[1024] = {};
    std::string status_;
    bool statusIsError_ = false;
    std::string log_;
    std::string startupScene_;    // project default_scene, relative to the project
    bool startupSceneRead_ = false;
    std::vector<std::filesystem::path> packs_;
    std::vector<std::filesystem::path> models_;
    bool packsDirty_ = true;
    std::future<core::AssetImportResult> job_;
    std::string jobName_;

    // Filled by the file dialog callback, which may run on another thread.
    std::mutex browseMutex_;
    std::string browsed_;
    bool browsePending_ = false;

    std::filesystem::path destinationFor(const core::ProjectConfig *, const std::filesystem::path &source) const;
    void beginImport(core::AppContext &, const std::string &source);
    void finishImport(core::AppContext &);
    void drawPanel(core::AppContext &);
    static void onFilesChosen(void *self, const char *const *files, int filter);
};

} // namespace engine::assets

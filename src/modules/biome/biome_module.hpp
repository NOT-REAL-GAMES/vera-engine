#pragma once
#include "core/module.hpp"
#include "editor/node_editor.hpp"
#include "graph/biome_graph.hpp"
#include "modules/voxel/voxel_module.hpp"
#include <chrono>
#include <string>

namespace engine::biome {

// Biome node graphs: compiles a graph into a voxel generator and hosts the live
// node graph editor, palette editor and minimap. Requires the voxel module.
class BiomeModule final : public core::Module {
  public:
    explicit BiomeModule(voxel::VoxelModule &voxel) : voxel_(voxel) {}

    const char *name() const noexcept override { return "biome"; }
    bool parseArg(core::ArgCursor &) override;
    std::string helpText() const override;
    std::optional<int> runCommand(const core::AppOptions &) override;
    std::string windowSubtitle() const override;
    void start(core::AppContext &) override;
    void onEvent(const SDL_Event &, core::AppContext &) override;
    void update(core::AppContext &) override;

  private:
    voxel::VoxelModule &voxel_;
    bool active_ = false; // false when no voxel world is running (e.g. --scene)

    std::string presetName_ = "alpine";
    bool presetExplicit_ = false;
    std::string graphFile_;
    bool exportPreset_ = false;
    std::string exportPresetName_;
    std::string exportOut_;
    bool hasPaletteTint_ = false;
    float paletteTint_[3]{1.0f, 1.0f, 1.0f};

    editor::BiomeNodeEditor editor_;
    bool pendingRebuild_ = false;
    std::chrono::steady_clock::time_point lastEditTime_{};

    graph::BiomeGraph selectStartupGraph(const core::AppContext &, std::string &sourceOut) const;
    void startHeadless(core::AppContext &);
    void startInteractive(core::AppContext &);
    void pushCompiled();
    void pushPalette();
};

} // namespace engine::biome

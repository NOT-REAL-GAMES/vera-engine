#pragma once
#include "core/module.hpp"
#include <memory>
#include <span>
#include <string>

namespace engine::voxel {

// Runs Vera's procedural voxel world. Other modules (e.g. biome graphs) supply the
// generator callbacks and material palette through this module.
class VoxelModule final : public core::Module {
  public:
    const char *name() const noexcept override { return "voxel"; }
    void configure(const core::AppOptions &, const core::ProjectConfig *, core::RendererSetup &) override;
    void start(core::AppContext &) override;
    void stop(core::AppContext &) override;

    // False when another module claimed the scene (e.g. --scene), so no voxel world runs.
    bool active() const noexcept { return active_; }

    // Install a generator. `owner` keeps whatever gen.user_data points at alive until
    // the next generator replaces it; Vera drains its workers before the swap, so the
    // previous owner is released only once nothing references it.
    void setGenerator(std::shared_ptr<const void> owner, const VeraVoxelGenerator &gen);
    // Upload a custom palette, or pass an empty span to restore Vera's built-in one.
    void setPalette(std::span<const VeraVoxelMaterial> materials);

  private:
    bool active_ = false;
    std::string scene_;
    vera::Renderer *renderer_ = nullptr;
    std::shared_ptr<const void> owner_;
};

} // namespace engine::voxel

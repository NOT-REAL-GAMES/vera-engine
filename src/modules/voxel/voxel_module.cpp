#include "modules/voxel/voxel_module.hpp"
#include "core/empty_scene.hpp"
#include <stdexcept>

namespace engine::voxel {

void VoxelModule::configure(const core::AppOptions &o, const core::ProjectConfig *project, core::RendererSetup &setup) {
    active_ = (setup.config.scene == nullptr);
    if (!active_)
        return;
    // A world is generated for projects, headless renders and when a module asked for
    // one. Otherwise the editor opens empty.
    empty_ = !(requested_ || project != nullptr || o.headless);
    scene_ = "voxels:" + std::to_string(o.seed);
    setup.config.scene = scene_.c_str();
}

std::string VoxelModule::windowSubtitle() const {
    return empty() ? "Empty scene" : std::string();
}

void VoxelModule::start(core::AppContext &ctx) {
    if (!active_)
        return;
    renderer_ = &ctx.renderer;
    if (empty_)
        core::startEmptyScene(ctx);
}

void VoxelModule::stop(core::AppContext &) {
    if (renderer_ && (owner_ || empty_))
        renderer_->setVoxelGenerator(nullptr);
    owner_.reset();
    renderer_ = nullptr;
}

void VoxelModule::setGenerator(std::shared_ptr<const void> owner, const VeraVoxelGenerator &gen) {
    if (!renderer_)
        throw std::runtime_error("VoxelModule::setGenerator called while the voxel world is not running");
    renderer_->setVoxelGenerator(&gen); // drains Vera workers before the swap
    owner_ = std::move(owner);
    empty_ = false;
}

void VoxelModule::setPalette(std::span<const VeraVoxelMaterial> materials) {
    if (!renderer_)
        throw std::runtime_error("VoxelModule::setPalette called while the voxel world is not running");
    renderer_->setVoxelPalette(materials);
}

} // namespace engine::voxel

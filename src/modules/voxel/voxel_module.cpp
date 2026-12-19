#include "modules/voxel/voxel_module.hpp"
#include <stdexcept>

namespace engine::voxel {

void VoxelModule::configure(const core::AppOptions &o, const core::ProjectConfig *, VeraConfig &cfg) {
    scene_ = "voxels:" + std::to_string(o.seed);
    cfg.scene = scene_.c_str();
}

void VoxelModule::start(core::AppContext &ctx) { renderer_ = &ctx.renderer; }

void VoxelModule::stop(core::AppContext &) {
    if (renderer_ && owner_)
        renderer_->setVoxelGenerator(nullptr);
    owner_.reset();
    renderer_ = nullptr;
}

void VoxelModule::setGenerator(std::shared_ptr<const void> owner, const VeraVoxelGenerator &gen) {
    if (!renderer_)
        throw std::runtime_error("VoxelModule::setGenerator called before the renderer started");
    renderer_->setVoxelGenerator(&gen); // drains Vera workers before the swap
    owner_ = std::move(owner);
}

void VoxelModule::setPalette(std::span<const VeraVoxelMaterial> materials) {
    if (!renderer_)
        throw std::runtime_error("VoxelModule::setPalette called before the renderer started");
    renderer_->setVoxelPalette(materials);
}

} // namespace engine::voxel

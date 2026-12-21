#pragma once
#include "core/module.hpp"

namespace engine::core {

// An editor with no world provider still needs depth, lighting and live
// placements. Use the same air-only scene as the stock empty voxel editor.
inline bool supplyEmptyScene(RendererSetup &setup) {
    if (setup.config.scene || !setup.requiresWorld) return false;
    setup.config.scene = "voxels:0";
    return true;
}

inline void startEmptyScene(AppContext &ctx) {
    VeraVoxelGenerator gen{};
    gen.eval_column = [](void *, float, float, VeraVoxelColumn *out) {
        *out = {};
        out->height = -4096.0f;
        out->water_level = -1.0e6f;
    };
    gen.eval_voxel = [](void *, float, float, float, const VeraVoxelColumn *, float, uint32_t) -> uint8_t {
        return 0;
    };
    gen.default_water_level = -1.0e6f;
    gen.generation = 1;
    ctx.renderer.setVoxelGenerator(&gen);
    ctx.label = "Empty scene";
    if (!ctx.options.hasCustomEye)
        ctx.camera.lookAt({0.0, 1.5, 5.0}, {0.0, 1.0, 0.0});
}
} // namespace engine::core

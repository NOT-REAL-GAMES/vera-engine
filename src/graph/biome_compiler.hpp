#pragma once
#include "graph/biome_graph.hpp"
#include <vera/vera.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace engine::graph {

struct CompiledOp {
    NodeKind kind = NodeKind::Constant;
    uint16_t inReg[3]{0, 0, 0};
    uint16_t outReg[3]{0, 0, 0};
    float p0 = 0.0f;
    float p1 = 0.0f;
    float p2 = 0.0f;
    float p3 = 0.0f;
    int32_t i0 = 0;
    uint32_t seed = 0;
};

class CompiledBiomeGraph {
  public:
    static constexpr uint16_t kMaxRegs = 256;

    uint64_t seed = 1337;
    uint64_t generation = 1;
    float defaultWaterLevel = -2.25f;
    bool valid = false;
    bool hasCave3D = false;
    std::string error;

    // Register indices for inputs & outputs
    uint16_t regCount = 0;
    uint16_t regHeight = 0;
    uint16_t regWater = 0;
    uint16_t regCave = 0;
    uint16_t regSurfaceMat = 0;
    uint16_t regSubMat = 0;
    uint16_t regCliffMat = 0;
    uint16_t regTreeDensity = 0;

    std::vector<float> constInit; // initial register values (defaults for unconnected pins)
    std::vector<CompiledOp> heightOps;
    std::vector<CompiledOp> columnOps;
    std::vector<CompiledOp> caveOps;

    float evalHeightOnly(float x, float z) const noexcept;
    VeraVoxelColumn evalColumn(float x, float z) const noexcept;
    uint8_t evalVoxel(float x, float y, float z, const VeraVoxelColumn &col,
                      float voxelSize, uint32_t lod) const noexcept;

    // Build a VeraVoxelGenerator pointing to this compiled snapshot. Caller must keep
    // this snapshot alive until vera_set_voxel_generator swaps it out or Vera is destroyed.
    VeraVoxelGenerator asVeraGenerator() const noexcept;
};

std::shared_ptr<const CompiledBiomeGraph> compileBiomeGraph(const BiomeGraph &graph, uint64_t generation = 1);

} // namespace engine::graph

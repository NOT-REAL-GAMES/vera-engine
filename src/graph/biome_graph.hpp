#pragma once
#include <vera/vera.h>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace engine::graph {

enum class PinType : uint8_t {
    Float = 0,
    Material = 1,
};

enum class NodeCategory : uint8_t {
    Inputs = 0,
    Noise = 1,
    Math = 2,
    Biome = 3,
};

enum class NodeKind : uint16_t {
    // Inputs
    WorldCoord = 0,
    Constant,
    MaterialId,
    // Noise & Warp
    FBM2D,
    RidgedNoise2D,
    ValueNoise2D,
    Perlin2D,
    Voronoi2D,
    DomainWarp2D,
    CaveNoise3D,
    RiverCarve,
    ErosionDetail,
    // Math & Shaping
    Add,
    Sub,
    Mul,
    Min,
    Max,
    Clamp,
    Abs,
    Power,
    Smoothstep,
    Remap,
    Lerp,
    Terrace,
    Curve,
    // Biome / Terrain
    HeightMask,
    SlopeMask,
    MaterialBlend,
    ClimateMap,
    BiomeBlend4,
    OutputTerrain,
    Count
};

struct MaterialMeta {
    uint16_t id;
    const char *name;
    float r, g, b; // approximate sRGB for UI swatches & 2D minimap
};

const std::array<MaterialMeta, 24> &voxelMaterials() noexcept;
const MaterialMeta &voxelMaterialMeta(uint16_t id) noexcept;
std::array<VeraVoxelMaterial, VERA_VOXEL_PALETTE_SIZE> defaultVoxelPalette() noexcept;
float linearToSrgb(float c) noexcept;
float srgbToLinear(float c) noexcept;

struct NodeKindMeta {
    NodeKind kind;
    const char *idName;      // stable JSON key
    const char *displayName; // UI title
    NodeCategory category;
};

const NodeKindMeta &nodeKindMeta(NodeKind kind) noexcept;
std::optional<NodeKind> nodeKindFromName(const std::string &name) noexcept;
const char *nodeCategoryName(NodeCategory cat) noexcept;

struct Pin {
    uint32_t id = 0;
    uint32_t nodeId = 0;
    std::string name;
    PinType type = PinType::Float;
    bool isOutput = false;
    float defaultValue = 0.0f; // for Float or Material index
};

struct NodeParams {
    // General numeric / Constant / Clamp / Remap / Smoothstep / HeightMask / SlopeMask / Terrace
    float value = 0.0f;
    float minVal = 0.0f;
    float maxVal = 1.0f;
    float outMin = 0.0f;
    float outMax = 1.0f;
    float smoothness = 0.15f;
    int steps = 6;
    // Noise / Warp
    float scale = 0.01f;
    int octaves = 4;
    float lacunarity = 2.03f;
    float gain = 0.5f;
    float warpAmp = 24.0f;
    int seedOffset = 0;
    // Material
    uint16_t materialId = 0;

    // ClimateMap
    float tempScale = 0.0018f;
    float moistScale = 0.0021f;
    float contScale = 0.0012f;

    // BiomeBlend4 (4 biome climate centers + transition sharpness)
    std::array<float, 4> biomeTemp{0.18f, 0.48f, 0.84f, 0.56f};
    std::array<float, 4> biomeMoist{0.74f, 0.78f, 0.18f, 0.42f};
    float sharpness = 6.5f;

    // RiverCarve
    float riverWidth = 0.065f;
    float riverDepth = 16.0f;

    // ErosionDetail
    float strength = 10.0f;
    float ridgeSharpness = 1.35f;
    float talusBias = 0.45f;

    // Curve (monotonic cubic Hermite spline with 2..6 control points)
    static constexpr int kMaxCurvePoints = 6;
    int curveCount = 4;
    std::array<float, kMaxCurvePoints> curveT{0.0f, 0.33f, 0.66f, 1.0f, 1.0f, 1.0f};
    std::array<float, kMaxCurvePoints> curveV{0.0f, 0.20f, 0.80f, 1.0f, 1.0f, 1.0f};
};

// Monotonic cubic Hermite (Fritsch-Carlson) evaluation of a Curve node's control points.
// Remaps x from [p.minVal, p.maxVal] into [0, 1] and clamps outside endpoint range.
float evalMonotonicCurve(const NodeParams &p, float x) noexcept;

struct Node {
    uint32_t id = 0;
    NodeKind kind = NodeKind::Constant;
    std::string label;
    float posX = 0.0f;
    float posY = 0.0f;
    NodeParams params{};
    std::vector<Pin> inputs;
    std::vector<Pin> outputs;
};

struct Link {
    uint32_t id = 0;
    uint32_t fromPin = 0; // output pin id
    uint32_t toPin = 0;   // input pin id
};

class BiomeGraph {
  public:
    std::string name = "Untitled Biome";
    uint64_t seed = 1337;
    uint32_t nextNodeId = 1;
    uint32_t nextPinId = 1;
    uint32_t nextLinkId = 1;
    std::vector<Node> nodes;
    std::vector<Link> links;
    bool useCustomPalette = false;
    std::array<VeraVoxelMaterial, VERA_VOXEL_PALETTE_SIZE> palette{};

    BiomeGraph();
    void clear();
    void resetPalette();
    uint32_t addNode(NodeKind kind, float x = 0.0f, float y = 0.0f, const std::string &customLabel = "");
    bool removeNode(uint32_t nodeId);

    // Adds a directed link from an output pin to an input pin.
    // Returns new link ID on success, or 0 if invalid types or if it would create a cycle.
    // Replaces any existing link feeding toPin.
    uint32_t addLink(uint32_t fromPin, uint32_t toPin);
    bool removeLink(uint32_t linkId);
    bool removeLinksForPin(uint32_t pinId);

    bool wouldCreateCycle(uint32_t fromNodeId, uint32_t toNodeId) const;

    Node *findNode(uint32_t nodeId) noexcept;
    const Node *findNode(uint32_t nodeId) const noexcept;
    const Pin *findPin(uint32_t pinId) const noexcept;
    Pin *findPin(uint32_t pinId) noexcept;
    const Node *findOutputNode() const noexcept;

    uint32_t outputPin(uint32_t nodeId, size_t index = 0) const noexcept;
    uint32_t inputPin(uint32_t nodeId, size_t index = 0) const noexcept;
};

enum class PresetId : uint8_t {
    AlpinePeaks = 0,
    RedrockMesas = 1,
    Archipelago = 2,
    EmeraldHighlands = 3,
    Continents = 4,
    Count
};

const char *presetName(PresetId id) noexcept;
std::optional<PresetId> presetFromString(const std::string &s) noexcept;
BiomeGraph makePreset(PresetId id, uint64_t seed = 1337);

} // namespace engine::graph

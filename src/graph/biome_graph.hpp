#pragma once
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
    // Biome / Terrain
    HeightMask,
    SlopeMask,
    MaterialBlend,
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
};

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

    void clear();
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
    Count
};

const char *presetName(PresetId id) noexcept;
std::optional<PresetId> presetFromString(const std::string &s) noexcept;
BiomeGraph makePreset(PresetId id, uint64_t seed = 1337);

} // namespace engine::graph

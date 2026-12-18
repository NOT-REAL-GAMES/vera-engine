#include "graph/biome_graph.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <unordered_set>

namespace engine::graph {

const std::array<MaterialMeta, 24> &voxelMaterials() noexcept {
    static constexpr std::array<MaterialMeta, 24> kMats{{
        {0, "Meadow Grass", 0.34f, 0.58f, 0.22f},
        {1, "Forest Moss", 0.21f, 0.42f, 0.17f},
        {2, "Savanna Grass", 0.54f, 0.52f, 0.28f},
        {3, "Topsoil Dirt", 0.38f, 0.27f, 0.18f},
        {4, "Cliff Limestone", 0.56f, 0.57f, 0.58f},
        {5, "Dark Basalt", 0.27f, 0.28f, 0.31f},
        {6, "Warm Sandstone", 0.72f, 0.48f, 0.31f},
        {7, "Beach Sand", 0.79f, 0.72f, 0.54f},
        {8, "River Gravel", 0.48f, 0.47f, 0.45f},
        {9, "Alpine Snow", 0.91f, 0.93f, 0.97f},
        {10, "Glacier Ice", 0.58f, 0.80f, 0.92f},
        {11, "Oak Bark", 0.34f, 0.23f, 0.16f},
        {12, "Birch Bark", 0.82f, 0.79f, 0.73f},
        {13, "Pine Needles", 0.16f, 0.34f, 0.18f},
        {14, "Oak Foliage", 0.28f, 0.52f, 0.20f},
        {15, "Autumn Foliage", 0.76f, 0.38f, 0.15f},
        {16, "Ruin Stone", 0.66f, 0.64f, 0.60f},
        {17, "Mossy Stone", 0.42f, 0.51f, 0.38f},
        {18, "Amber Crystal", 0.98f, 0.76f, 0.28f},
        {19, "Cyan Crystal", 0.32f, 0.91f, 0.98f},
        {20, "Clear Water", 0.18f, 0.46f, 0.56f},
        {21, "Copper Trim", 0.84f, 0.58f, 0.42f},
        {22, "Coral Flower", 0.82f, 0.26f, 0.29f},
        {23, "Gold Flower", 0.78f, 0.66f, 0.20f},
    }};
    return kMats;
}

const MaterialMeta &voxelMaterialMeta(uint16_t id) noexcept {
    const auto &m = voxelMaterials();
    return m[id % m.size()];
}

std::array<VeraVoxelMaterial, VERA_VOXEL_PALETTE_SIZE> defaultVoxelPalette() noexcept {
    std::array<VeraVoxelMaterial, VERA_VOXEL_PALETTE_SIZE> out{};
    vera_get_voxel_palette(nullptr, out.data(), uint32_t(out.size()));
    return out;
}

float linearToSrgb(float c) noexcept {
    c = std::clamp(c, 0.0f, 1.0f);
    return (c <= 0.0031308f) ? (12.92f * c) : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
}

float srgbToLinear(float c) noexcept {
    c = std::clamp(c, 0.0f, 1.0f);
    return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

float evalMonotonicCurve(const NodeParams &p, float x) noexcept {
    const int n = std::clamp(p.curveCount, 2, NodeParams::kMaxCurvePoints);
    // Sort local copy by t to guarantee monotone domain
    std::array<std::pair<float, float>, NodeParams::kMaxCurvePoints> pts{};
    for (int i = 0; i < n; ++i)
        pts[i] = {p.curveT[i], p.curveV[i]};
    std::sort(pts.begin(), pts.begin() + n, [](const auto &a, const auto &b) { return a.first < b.first; });

    const float span = p.maxVal - p.minVal;
    const float u = (std::abs(span) > 1e-6f) ? (x - p.minVal) / span : 0.0f;
    if (u <= pts[0].first)
        return pts[0].second;
    if (u >= pts[n - 1].first)
        return pts[n - 1].second;

    // Fritsch-Carlson monotonic cubic Hermite tangents
    float d[NodeParams::kMaxCurvePoints]{};
    float h[NodeParams::kMaxCurvePoints]{};
    float m[NodeParams::kMaxCurvePoints]{};
    for (int i = 0; i < n - 1; ++i) {
        h[i] = std::max(1e-5f, pts[i + 1].first - pts[i].first);
        d[i] = (pts[i + 1].second - pts[i].second) / h[i];
    }
    m[0] = d[0];
    m[n - 1] = d[n - 2];
    for (int i = 1; i < n - 1; ++i) {
        if (d[i - 1] * d[i] <= 0.0f) {
            m[i] = 0.0f;
        } else {
            m[i] = 0.5f * (d[i - 1] + d[i]);
        }
    }
    for (int i = 0; i < n - 1; ++i) {
        if (std::abs(d[i]) < 1e-6f) {
            m[i] = 0.0f;
            m[i + 1] = 0.0f;
        } else {
            float a = m[i] / d[i];
            float b = m[i + 1] / d[i];
            float r2 = a * a + b * b;
            if (r2 > 9.0f) {
                float tau = 3.0f / std::sqrt(r2);
                m[i] = tau * a * d[i];
                m[i + 1] = tau * b * d[i];
            }
        }
    }

    int seg = 0;
    for (int i = 0; i < n - 1; ++i) {
        if (u >= pts[i].first && u <= pts[i + 1].first) {
            seg = i;
            break;
        }
    }
    const float t = std::clamp((u - pts[seg].first) / h[seg], 0.0f, 1.0f);
    const float t2 = t * t;
    const float t3 = t2 * t;
    const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
    const float h10 = t3 - 2.0f * t2 + t;
    const float h01 = -2.0f * t3 + 3.0f * t2;
    const float h11 = t3 - t2;
    return h00 * pts[seg].second + h10 * h[seg] * m[seg] + h01 * pts[seg + 1].second + h11 * h[seg] * m[seg + 1];
}

static constexpr std::array<NodeKindMeta, size_t(NodeKind::Count)> kNodeKinds{{
    {NodeKind::WorldCoord, "WorldCoord", "World Coord", NodeCategory::Inputs},
    {NodeKind::Constant, "Constant", "Constant", NodeCategory::Inputs},
    {NodeKind::MaterialId, "MaterialId", "Material", NodeCategory::Inputs},
    {NodeKind::FBM2D, "FBM2D", "FBM 2D", NodeCategory::Noise},
    {NodeKind::RidgedNoise2D, "RidgedNoise2D", "Ridged Noise 2D", NodeCategory::Noise},
    {NodeKind::ValueNoise2D, "ValueNoise2D", "Value Noise 2D", NodeCategory::Noise},
    {NodeKind::Perlin2D, "Perlin2D", "Perlin 2D", NodeCategory::Noise},
    {NodeKind::Voronoi2D, "Voronoi2D", "Voronoi 2D", NodeCategory::Noise},
    {NodeKind::DomainWarp2D, "DomainWarp2D", "Domain Warp 2D", NodeCategory::Noise},
    {NodeKind::CaveNoise3D, "CaveNoise3D", "Cave Noise 3D", NodeCategory::Noise},
    {NodeKind::RiverCarve, "RiverCarve", "River Carve", NodeCategory::Noise},
    {NodeKind::ErosionDetail, "ErosionDetail", "Erosion Detail", NodeCategory::Noise},
    {NodeKind::Add, "Add", "Add", NodeCategory::Math},
    {NodeKind::Sub, "Sub", "Subtract", NodeCategory::Math},
    {NodeKind::Mul, "Mul", "Multiply", NodeCategory::Math},
    {NodeKind::Min, "Min", "Min", NodeCategory::Math},
    {NodeKind::Max, "Max", "Max", NodeCategory::Math},
    {NodeKind::Clamp, "Clamp", "Clamp", NodeCategory::Math},
    {NodeKind::Abs, "Abs", "Abs", NodeCategory::Math},
    {NodeKind::Power, "Power", "Power", NodeCategory::Math},
    {NodeKind::Smoothstep, "Smoothstep", "Smoothstep", NodeCategory::Math},
    {NodeKind::Remap, "Remap", "Remap", NodeCategory::Math},
    {NodeKind::Lerp, "Lerp", "Lerp", NodeCategory::Math},
    {NodeKind::Terrace, "Terrace", "Terrace", NodeCategory::Math},
    {NodeKind::Curve, "Curve", "Curve", NodeCategory::Math},
    {NodeKind::HeightMask, "HeightMask", "Height Mask", NodeCategory::Biome},
    {NodeKind::SlopeMask, "SlopeMask", "Slope Mask", NodeCategory::Biome},
    {NodeKind::MaterialBlend, "MaterialBlend", "Material Blend", NodeCategory::Biome},
    {NodeKind::ClimateMap, "ClimateMap", "Climate Map", NodeCategory::Biome},
    {NodeKind::BiomeBlend4, "BiomeBlend4", "Biome Blend 4", NodeCategory::Biome},
    {NodeKind::OutputTerrain, "OutputTerrain", "Output Terrain", NodeCategory::Biome},
}};

const NodeKindMeta &nodeKindMeta(NodeKind kind) noexcept {
    size_t idx = size_t(kind);
    if (idx >= kNodeKinds.size())
        idx = 0;
    return kNodeKinds[idx];
}

std::optional<NodeKind> nodeKindFromName(const std::string &name) noexcept {
    for (const auto &m : kNodeKinds) {
        if (name == m.idName)
            return m.kind;
    }
    return std::nullopt;
}

const char *nodeCategoryName(NodeCategory cat) noexcept {
    switch (cat) {
    case NodeCategory::Inputs: return "Inputs";
    case NodeCategory::Noise: return "Noise & Warp";
    case NodeCategory::Math: return "Math & Shaping";
    case NodeCategory::Biome: return "Biome & Terrain";
    }
    return "Other";
}

BiomeGraph::BiomeGraph() {
    resetPalette();
}

void BiomeGraph::resetPalette() {
    palette = defaultVoxelPalette();
    useCustomPalette = false;
}

void BiomeGraph::clear() {
    nodes.clear();
    links.clear();
    nextNodeId = 1;
    nextPinId = 1;
    nextLinkId = 1;
    resetPalette();
}

uint32_t BiomeGraph::addNode(NodeKind kind, float x, float y, const std::string &customLabel) {
    Node n{};
    n.id = nextNodeId++;
    n.kind = kind;
    n.label = customLabel.empty() ? nodeKindMeta(kind).displayName : customLabel;
    n.posX = x;
    n.posY = y;

    auto addIn = [&](const char *name, PinType type, float defVal = 0.0f) {
        n.inputs.push_back(Pin{nextPinId++, n.id, name, type, false, defVal});
    };
    auto addOut = [&](const char *name, PinType type) {
        n.outputs.push_back(Pin{nextPinId++, n.id, name, type, true, 0.0f});
    };

    switch (kind) {
    case NodeKind::WorldCoord:
        addOut("X", PinType::Float);
        addOut("Z", PinType::Float);
        addOut("Y", PinType::Float);
        break;
    case NodeKind::Constant:
        n.params.value = 1.0f;
        addOut("Val", PinType::Float);
        break;
    case NodeKind::MaterialId:
        n.params.materialId = 0;
        addOut("Mat", PinType::Material);
        break;
    case NodeKind::FBM2D:
        n.params.scale = 0.008f;
        n.params.octaves = 5;
        n.params.lacunarity = 2.03f;
        n.params.gain = 0.5f;
        addIn("X", PinType::Float, 0.0f);
        addIn("Z", PinType::Float, 0.0f);
        addOut("Val", PinType::Float);
        break;
    case NodeKind::RidgedNoise2D:
        n.params.scale = 0.0055f;
        n.params.octaves = 5;
        n.params.lacunarity = 2.07f;
        n.params.gain = 0.5f;
        addIn("X", PinType::Float, 0.0f);
        addIn("Z", PinType::Float, 0.0f);
        addOut("Val", PinType::Float);
        break;
    case NodeKind::ValueNoise2D:
    case NodeKind::Perlin2D:
        n.params.scale = 0.015f;
        addIn("X", PinType::Float, 0.0f);
        addIn("Z", PinType::Float, 0.0f);
        addOut("Val", PinType::Float);
        break;
    case NodeKind::Voronoi2D:
        n.params.scale = 0.006f;
        addIn("X", PinType::Float, 0.0f);
        addIn("Z", PinType::Float, 0.0f);
        addOut("F1", PinType::Float);
        addOut("Cell", PinType::Float);
        break;
    case NodeKind::DomainWarp2D:
        n.params.scale = 0.0045f;
        n.params.warpAmp = 32.0f;
        n.params.octaves = 3;
        addIn("X", PinType::Float, 0.0f);
        addIn("Z", PinType::Float, 0.0f);
        addOut("WX", PinType::Float);
        addOut("WZ", PinType::Float);
        break;
    case NodeKind::CaveNoise3D:
        n.params.scale = 0.045f;
        n.params.octaves = 2;
        n.params.minVal = 0.62f; // threshold above which cave carves air
        addIn("X", PinType::Float, 0.0f);
        addIn("Y", PinType::Float, 0.0f);
        addIn("Z", PinType::Float, 0.0f);
        addOut("Density", PinType::Float);
        break;
    case NodeKind::Add:
    case NodeKind::Sub:
    case NodeKind::Mul:
    case NodeKind::Min:
    case NodeKind::Max:
        addIn("A", PinType::Float, 0.0f);
        addIn("B", PinType::Float, (kind == NodeKind::Mul) ? 1.0f : 0.0f);
        addOut("Out", PinType::Float);
        break;
    case NodeKind::Clamp:
        n.params.minVal = 0.0f;
        n.params.maxVal = 1.0f;
        addIn("In", PinType::Float, 0.0f);
        addOut("Out", PinType::Float);
        break;
    case NodeKind::Abs:
        addIn("In", PinType::Float, 0.0f);
        addOut("Out", PinType::Float);
        break;
    case NodeKind::Power:
        n.params.value = 2.0f;
        addIn("Base", PinType::Float, 0.5f);
        addIn("Exp", PinType::Float, 2.0f);
        addOut("Out", PinType::Float);
        break;
    case NodeKind::Smoothstep:
        n.params.minVal = 0.0f;
        n.params.maxVal = 1.0f;
        addIn("In", PinType::Float, 0.5f);
        addOut("Out", PinType::Float);
        break;
    case NodeKind::Remap:
        n.params.minVal = 0.0f;
        n.params.maxVal = 1.0f;
        n.params.outMin = -10.0f;
        n.params.outMax = 40.0f;
        addIn("In", PinType::Float, 0.5f);
        addOut("Out", PinType::Float);
        break;
    case NodeKind::Lerp:
        addIn("A", PinType::Float, 0.0f);
        addIn("B", PinType::Float, 1.0f);
        addIn("T", PinType::Float, 0.5f);
        addOut("Out", PinType::Float);
        break;
    case NodeKind::Terrace:
        n.params.steps = 6;
        n.params.minVal = -10.0f;
        n.params.maxVal = 60.0f;
        n.params.smoothness = 0.2f;
        addIn("In", PinType::Float, 0.0f);
        addOut("Out", PinType::Float);
        break;
    case NodeKind::HeightMask:
        n.params.minVal = 18.0f;
        n.params.maxVal = 36.0f;
        n.params.smoothness = 4.0f;
        addIn("Height", PinType::Float, 0.0f);
        addOut("Mask", PinType::Float);
        break;
    case NodeKind::SlopeMask:
        n.params.minVal = 0.65f;
        n.params.maxVal = 1.15f;
        addOut("Mask", PinType::Float);
        break;
    case NodeKind::RiverCarve:
        n.params.scale = 0.0026f;
        n.params.warpAmp = 55.0f;
        n.params.riverWidth = 0.065f;
        n.params.riverDepth = 16.0f;
        n.params.smoothness = 0.45f;
        n.params.seedOffset = 17;
        addIn("X", PinType::Float, 0.0f);
        addIn("Z", PinType::Float, 0.0f);
        addIn("Height", PinType::Float, 10.0f);
        addIn("WaterLevel", PinType::Float, -2.25f);
        addOut("CarvedHeight", PinType::Float);
        addOut("RiverMask", PinType::Float);
        break;
    case NodeKind::ErosionDetail:
        n.params.scale = 0.014f;
        n.params.strength = 10.0f;
        n.params.ridgeSharpness = 1.35f;
        n.params.talusBias = 0.45f;
        n.params.octaves = 4;
        n.params.seedOffset = 31;
        addIn("X", PinType::Float, 0.0f);
        addIn("Z", PinType::Float, 0.0f);
        addIn("Height", PinType::Float, 10.0f);
        addOut("ErodedHeight", PinType::Float);
        addOut("ErosionMask", PinType::Float);
        break;
    case NodeKind::Curve:
        n.params.minVal = 0.0f;
        n.params.maxVal = 1.0f;
        n.params.curveCount = 4;
        n.params.curveT = {0.0f, 0.33f, 0.66f, 1.0f, 1.0f, 1.0f};
        n.params.curveV = {0.0f, 0.20f, 0.80f, 1.0f, 1.0f, 1.0f};
        addIn("X", PinType::Float, 0.5f);
        addOut("Out", PinType::Float);
        break;
    case NodeKind::MaterialBlend:
        n.params.value = 0.5f; // threshold
        addIn("Mat A", PinType::Material, 0.0f);
        addIn("Mat B", PinType::Material, 4.0f);
        addIn("Mask", PinType::Float, 0.0f);
        addOut("Mat", PinType::Material);
        break;
    case NodeKind::ClimateMap:
        n.params.tempScale = 0.0018f;
        n.params.moistScale = 0.0021f;
        n.params.contScale = 0.0012f;
        n.params.warpAmp = 65.0f;
        n.params.seedOffset = 5;
        addIn("X", PinType::Float, 0.0f);
        addIn("Z", PinType::Float, 0.0f);
        addOut("Temperature", PinType::Float);
        addOut("Moisture", PinType::Float);
        addOut("Continentalness", PinType::Float);
        break;
    case NodeKind::BiomeBlend4:
        n.params.biomeTemp = {0.18f, 0.48f, 0.84f, 0.56f};
        n.params.biomeMoist = {0.74f, 0.78f, 0.18f, 0.42f};
        n.params.sharpness = 6.5f;
        addIn("Temp", PinType::Float, 0.5f);
        addIn("Moist", PinType::Float, 0.5f);
        addIn("H0", PinType::Float, 34.0f);
        addIn("H1", PinType::Float, 14.0f);
        addIn("H2", PinType::Float, 22.0f);
        addIn("H3", PinType::Float, 4.0f);
        addIn("Mat0", PinType::Material, 9.0f);
        addIn("Mat1", PinType::Material, 0.0f);
        addIn("Mat2", PinType::Material, 6.0f);
        addIn("Mat3", PinType::Material, 7.0f);
        addIn("Trees0", PinType::Float, 0.12f);
        addIn("Trees1", PinType::Float, 0.55f);
        addIn("Trees2", PinType::Float, 0.03f);
        addIn("Trees3", PinType::Float, 0.10f);
        addOut("Height", PinType::Float);
        addOut("Material", PinType::Material);
        addOut("TreeDensity", PinType::Float);
        addOut("DominantBiome", PinType::Float);
        break;
    case NodeKind::OutputTerrain:
        addIn("Height", PinType::Float, 4.0f);
        addIn("WaterLevel", PinType::Float, -2.25f);
        addIn("CaveDensity", PinType::Float, 0.0f);
        addIn("SurfaceMat", PinType::Material, 0.0f);
        addIn("SubsurfaceMat", PinType::Material, 3.0f);
        addIn("CliffMat", PinType::Material, 4.0f);
        addIn("TreeDensity", PinType::Float, 0.25f);
        break;
    case NodeKind::Count:
        break;
    }

    uint32_t id = n.id;
    nodes.push_back(std::move(n));
    return id;
}

bool BiomeGraph::removeNode(uint32_t nodeId) {
    auto it = std::find_if(nodes.begin(), nodes.end(), [&](const Node &n) { return n.id == nodeId; });
    if (it == nodes.end() || it->kind == NodeKind::OutputTerrain)
        return false; // never delete the OutputTerrain sink
    std::unordered_set<uint32_t> pinIds;
    for (const auto &p : it->inputs) pinIds.insert(p.id);
    for (const auto &p : it->outputs) pinIds.insert(p.id);
    links.erase(std::remove_if(links.begin(), links.end(), [&](const Link &l) {
                    return pinIds.count(l.fromPin) || pinIds.count(l.toPin);
                }),
                links.end());
    nodes.erase(it);
    return true;
}

bool BiomeGraph::wouldCreateCycle(uint32_t fromNodeId, uint32_t toNodeId) const {
    if (fromNodeId == toNodeId)
        return true;
    // Adding edge fromNodeId -> toNodeId creates a cycle iff fromNodeId is reachable from toNodeId.
    std::vector<uint32_t> stack{toNodeId};
    std::unordered_set<uint32_t> visited;
    while (!stack.empty()) {
        uint32_t cur = stack.back();
        stack.pop_back();
        if (cur == fromNodeId)
            return true;
        if (!visited.insert(cur).second)
            continue;
        const Node *cn = findNode(cur);
        if (!cn)
            continue;
        for (const auto &outP : cn->outputs) {
            for (const auto &l : links) {
                if (l.fromPin == outP.id) {
                    if (const Pin *dst = findPin(l.toPin))
                        stack.push_back(dst->nodeId);
                }
            }
        }
    }
    return false;
}

uint32_t BiomeGraph::addLink(uint32_t fromPin, uint32_t toPin) {
    const Pin *src = findPin(fromPin);
    const Pin *dst = findPin(toPin);
    if (!src || !dst)
        return 0;
    // Allow user to drag from input to output by swapping
    if (!src->isOutput && dst->isOutput) {
        std::swap(fromPin, toPin);
        std::swap(src, dst);
    }
    if (!src->isOutput || dst->isOutput)
        return 0;
    if (src->type != dst->type)
        return 0;
    if (wouldCreateCycle(src->nodeId, dst->nodeId))
        return 0;
    // Replace existing link driving toPin
    removeLinksForPin(toPin);
    Link l{nextLinkId++, fromPin, toPin};
    links.push_back(l);
    return l.id;
}

bool BiomeGraph::removeLink(uint32_t linkId) {
    auto it = std::find_if(links.begin(), links.end(), [&](const Link &l) { return l.id == linkId; });
    if (it == links.end())
        return false;
    links.erase(it);
    return true;
}

bool BiomeGraph::removeLinksForPin(uint32_t pinId) {
    size_t before = links.size();
    links.erase(std::remove_if(links.begin(), links.end(), [&](const Link &l) {
                    return l.fromPin == pinId || l.toPin == pinId;
                }),
                links.end());
    return links.size() != before;
}

Node *BiomeGraph::findNode(uint32_t nodeId) noexcept {
    for (auto &n : nodes)
        if (n.id == nodeId)
            return &n;
    return nullptr;
}
const Node *BiomeGraph::findNode(uint32_t nodeId) const noexcept {
    for (const auto &n : nodes)
        if (n.id == nodeId)
            return &n;
    return nullptr;
}
Pin *BiomeGraph::findPin(uint32_t pinId) noexcept {
    for (auto &n : nodes) {
        for (auto &p : n.inputs)
            if (p.id == pinId) return &p;
        for (auto &p : n.outputs)
            if (p.id == pinId) return &p;
    }
    return nullptr;
}
const Pin *BiomeGraph::findPin(uint32_t pinId) const noexcept {
    for (const auto &n : nodes) {
        for (const auto &p : n.inputs)
            if (p.id == pinId) return &p;
        for (const auto &p : n.outputs)
            if (p.id == pinId) return &p;
    }
    return nullptr;
}
const Node *BiomeGraph::findOutputNode() const noexcept {
    for (const auto &n : nodes)
        if (n.kind == NodeKind::OutputTerrain)
            return &n;
    return nullptr;
}
uint32_t BiomeGraph::outputPin(uint32_t nodeId, size_t index) const noexcept {
    const Node *n = findNode(nodeId);
    return (n && index < n->outputs.size()) ? n->outputs[index].id : 0;
}
uint32_t BiomeGraph::inputPin(uint32_t nodeId, size_t index) const noexcept {
    const Node *n = findNode(nodeId);
    return (n && index < n->inputs.size()) ? n->inputs[index].id : 0;
}

const char *presetName(PresetId id) noexcept {
    switch (id) {
    case PresetId::AlpinePeaks: return "Alpine Peaks";
    case PresetId::RedrockMesas: return "Redrock Mesas";
    case PresetId::Archipelago: return "Archipelago";
    case PresetId::EmeraldHighlands: return "Emerald Highlands";
    case PresetId::Continents: return "Continents";
    case PresetId::Count: break;
    }
    return "Alpine Peaks";
}

std::optional<PresetId> presetFromString(const std::string &s) noexcept {
    std::string low;
    for (char c : s) {
        if (std::isalnum(static_cast<unsigned char>(c)))
            low.push_back(char(std::tolower(static_cast<unsigned char>(c))));
    }
    if (low == "alpine" || low == "alpinepeaks") return PresetId::AlpinePeaks;
    if (low == "redrock" || low == "redrockmesas" || low == "mesas") return PresetId::RedrockMesas;
    if (low == "archipelago" || low == "islands") return PresetId::Archipelago;
    if (low == "emerald" || low == "emeraldhighlands" || low == "highlands") return PresetId::EmeraldHighlands;
    if (low == "continents" || low == "continent" || low == "world" || low == "multibiome") return PresetId::Continents;
    return std::nullopt;
}

BiomeGraph makePreset(PresetId id, uint64_t seed) {
    BiomeGraph g;
    g.seed = seed;
    g.name = presetName(id);

    auto matNode = [&](uint16_t matId, float x, float y, const char *lbl = "") {
        uint32_t nid = g.addNode(NodeKind::MaterialId, x, y, lbl);
        g.findNode(nid)->params.materialId = matId;
        return nid;
    };
    auto constNode = [&](float v, float x, float y, const char *lbl = "") {
        uint32_t nid = g.addNode(NodeKind::Constant, x, y, lbl);
        g.findNode(nid)->params.value = v;
        return nid;
    };

    if (id == PresetId::AlpinePeaks) {
        uint32_t coord = g.addNode(NodeKind::WorldCoord, 30, 140);
        uint32_t warp = g.addNode(NodeKind::DomainWarp2D, 220, 100, "Alpine Warp");
        g.findNode(warp)->params.scale = 0.0038f;
        g.findNode(warp)->params.warpAmp = 42.0f;
        g.findNode(warp)->params.octaves = 3;
        g.addLink(g.outputPin(coord, 0), g.inputPin(warp, 0));
        g.addLink(g.outputPin(coord, 1), g.inputPin(warp, 1));

        uint32_t ridge = g.addNode(NodeKind::RidgedNoise2D, 450, 50, "Peak Ridges");
        g.findNode(ridge)->params.scale = 0.0036f;
        g.findNode(ridge)->params.octaves = 5;
        g.addLink(g.outputPin(warp, 0), g.inputPin(ridge, 0));
        g.addLink(g.outputPin(warp, 1), g.inputPin(ridge, 1));

        uint32_t pwr = g.addNode(NodeKind::Power, 670, 50, "Sharpen Peaks");
        g.findNode(pwr)->params.value = 2.15f;
        g.addLink(g.outputPin(ridge, 0), g.inputPin(pwr, 0));

        uint32_t peakH = g.addNode(NodeKind::Remap, 860, 50, "Mountain Height");
        g.findNode(peakH)->params.minVal = 0.0f;
        g.findNode(peakH)->params.maxVal = 1.0f;
        g.findNode(peakH)->params.outMin = -6.0f;
        g.findNode(peakH)->params.outMax = 88.0f;
        g.addLink(g.outputPin(pwr, 0), g.inputPin(peakH, 0));

        uint32_t valley = g.addNode(NodeKind::FBM2D, 450, 220, "Valley Hills");
        g.findNode(valley)->params.scale = 0.011f;
        g.findNode(valley)->params.octaves = 4;
        g.findNode(valley)->params.seedOffset = 17;
        g.addLink(g.outputPin(coord, 0), g.inputPin(valley, 0));
        g.addLink(g.outputPin(coord, 1), g.inputPin(valley, 1));

        uint32_t valleyH = g.addNode(NodeKind::Remap, 670, 220, "Hill Detail");
        g.findNode(valleyH)->params.outMin = -5.0f;
        g.findNode(valleyH)->params.outMax = 11.0f;
        g.addLink(g.outputPin(valley, 0), g.inputPin(valleyH, 0));

        uint32_t totalH = g.addNode(NodeKind::Add, 1080, 120, "Total Height");
        g.addLink(g.outputPin(peakH, 0), g.inputPin(totalH, 0));
        g.addLink(g.outputPin(valleyH, 0), g.inputPin(totalH, 1));

        uint32_t caves = g.addNode(NodeKind::CaveNoise3D, 860, 260, "Alpine Caverns");
        g.findNode(caves)->params.scale = 0.042f;
        g.findNode(caves)->params.minVal = 0.67f;
        g.addLink(g.outputPin(coord, 0), g.inputPin(caves, 0));
        g.addLink(g.outputPin(coord, 2), g.inputPin(caves, 1));
        g.addLink(g.outputPin(coord, 1), g.inputPin(caves, 2));

        uint32_t snowMask = g.addNode(NodeKind::HeightMask, 1080, 290, "Snow Line");
        g.findNode(snowMask)->params.minVal = 26.0f;
        g.findNode(snowMask)->params.maxVal = 180.0f;
        g.findNode(snowMask)->params.smoothness = 6.0f;
        g.addLink(g.outputPin(totalH, 0), g.inputPin(snowMask, 0));

        uint32_t slopeM = g.addNode(NodeKind::SlopeMask, 1080, 440, "Cliff Slope");
        g.findNode(slopeM)->params.minVal = 0.85f;
        g.findNode(slopeM)->params.maxVal = 1.35f;

        uint32_t mMoss = matNode(1, 860, 400, "Forest Moss");
        uint32_t mSnow = matNode(9, 860, 490, "Alpine Snow");
        uint32_t mCliff = matNode(4, 1080, 560, "Limestone");
        uint32_t mSub = matNode(3, 1280, 540, "Topsoil");

        uint32_t blendSnow = g.addNode(NodeKind::MaterialBlend, 1290, 340, "Moss / Snow");
        g.addLink(g.outputPin(mMoss, 0), g.inputPin(blendSnow, 0));
        g.addLink(g.outputPin(mSnow, 0), g.inputPin(blendSnow, 1));
        g.addLink(g.outputPin(snowMask, 0), g.inputPin(blendSnow, 2));

        uint32_t blendCliff = g.addNode(NodeKind::MaterialBlend, 1490, 380, "Apply Cliffs");
        g.addLink(g.outputPin(blendSnow, 0), g.inputPin(blendCliff, 0));
        g.addLink(g.outputPin(mCliff, 0), g.inputPin(blendCliff, 1));
        g.addLink(g.outputPin(slopeM, 0), g.inputPin(blendCliff, 2));

        uint32_t waterC = constNode(-2.5f, 1290, 170, "Lake Level");
        uint32_t treesC = constNode(0.32f, 1290, 240, "Pine Density");

        uint32_t out = g.addNode(NodeKind::OutputTerrain, 1710, 200);
        g.addLink(g.outputPin(totalH, 0), g.inputPin(out, 0));
        g.addLink(g.outputPin(waterC, 0), g.inputPin(out, 1));
        g.addLink(g.outputPin(caves, 0), g.inputPin(out, 2));
        g.addLink(g.outputPin(blendCliff, 0), g.inputPin(out, 3));
        g.addLink(g.outputPin(mSub, 0), g.inputPin(out, 4));
        g.addLink(g.outputPin(mCliff, 0), g.inputPin(out, 5));
        g.addLink(g.outputPin(treesC, 0), g.inputPin(out, 6));
    } else if (id == PresetId::RedrockMesas) {
        uint32_t coord = g.addNode(NodeKind::WorldCoord, 30, 150);
        uint32_t warp = g.addNode(NodeKind::DomainWarp2D, 220, 120, "Canyon Warp");
        g.findNode(warp)->params.scale = 0.0042f;
        g.findNode(warp)->params.warpAmp = 48.0f;
        g.findNode(warp)->params.octaves = 3;
        g.addLink(g.outputPin(coord, 0), g.inputPin(warp, 0));
        g.addLink(g.outputPin(coord, 1), g.inputPin(warp, 1));

        uint32_t fbm = g.addNode(NodeKind::FBM2D, 450, 90, "Mesa Strata");
        g.findNode(fbm)->params.scale = 0.0038f;
        g.findNode(fbm)->params.octaves = 4;
        g.addLink(g.outputPin(warp, 0), g.inputPin(fbm, 0));
        g.addLink(g.outputPin(warp, 1), g.inputPin(fbm, 1));

        uint32_t rawH = g.addNode(NodeKind::Remap, 670, 90, "Canyon Range");
        g.findNode(rawH)->params.outMin = -6.0f;
        g.findNode(rawH)->params.outMax = 58.0f;
        g.addLink(g.outputPin(fbm, 0), g.inputPin(rawH, 0));

        uint32_t ter = g.addNode(NodeKind::Terrace, 890, 90, "Mesa Terraces");
        g.findNode(ter)->params.steps = 5;
        g.findNode(ter)->params.minVal = -6.0f;
        g.findNode(ter)->params.maxVal = 58.0f;
        g.findNode(ter)->params.smoothness = 0.14f;
        g.addLink(g.outputPin(rawH, 0), g.inputPin(ter, 0));

        uint32_t dune = g.addNode(NodeKind::Perlin2D, 450, 260, "Sand Ripples");
        g.findNode(dune)->params.scale = 0.022f;
        g.addLink(g.outputPin(coord, 0), g.inputPin(dune, 0));
        g.addLink(g.outputPin(coord, 1), g.inputPin(dune, 1));

        uint32_t duneH = g.addNode(NodeKind::Remap, 670, 260, "Ripple Amp");
        g.findNode(duneH)->params.outMin = -1.2f;
        g.findNode(duneH)->params.outMax = 1.6f;
        g.addLink(g.outputPin(dune, 0), g.inputPin(duneH, 0));

        uint32_t totalH = g.addNode(NodeKind::Add, 1110, 140, "Mesa Height");
        g.addLink(g.outputPin(ter, 0), g.inputPin(totalH, 0));
        g.addLink(g.outputPin(duneH, 0), g.inputPin(totalH, 1));

        uint32_t plateauMask = g.addNode(NodeKind::HeightMask, 1110, 300, "Plateau Top");
        g.findNode(plateauMask)->params.minVal = 10.0f;
        g.findNode(plateauMask)->params.maxVal = 120.0f;
        g.findNode(plateauMask)->params.smoothness = 3.5f;
        g.addLink(g.outputPin(totalH, 0), g.inputPin(plateauMask, 0));

        uint32_t mSand = matNode(7, 890, 410, "Desert Sand");
        uint32_t mRed = matNode(6, 890, 500, "Red Sandstone");
        uint32_t mBasalt = matNode(5, 1110, 540, "Dark Basalt");

        uint32_t blendSurf = g.addNode(NodeKind::MaterialBlend, 1330, 360, "Basin / Mesa");
        g.addLink(g.outputPin(mSand, 0), g.inputPin(blendSurf, 0));
        g.addLink(g.outputPin(mRed, 0), g.inputPin(blendSurf, 1));
        g.addLink(g.outputPin(plateauMask, 0), g.inputPin(blendSurf, 2));

        uint32_t waterC = constNode(-14.0f, 1330, 170, "Dry Basin");
        uint32_t treesC = constNode(0.03f, 1330, 240, "Sparse Scrub");

        uint32_t out = g.addNode(NodeKind::OutputTerrain, 1580, 210);
        g.addLink(g.outputPin(totalH, 0), g.inputPin(out, 0));
        g.addLink(g.outputPin(waterC, 0), g.inputPin(out, 1));
        g.addLink(g.outputPin(blendSurf, 0), g.inputPin(out, 3));
        g.addLink(g.outputPin(mRed, 0), g.inputPin(out, 4));
        g.addLink(g.outputPin(mBasalt, 0), g.inputPin(out, 5));
        g.addLink(g.outputPin(treesC, 0), g.inputPin(out, 6));
    } else if (id == PresetId::Archipelago) {
        uint32_t coord = g.addNode(NodeKind::WorldCoord, 30, 150);
        uint32_t warp = g.addNode(NodeKind::DomainWarp2D, 220, 120, "Coast Warp");
        g.findNode(warp)->params.scale = 0.0048f;
        g.findNode(warp)->params.warpAmp = 36.0f;
        g.findNode(warp)->params.octaves = 3;
        g.addLink(g.outputPin(coord, 0), g.inputPin(warp, 0));
        g.addLink(g.outputPin(coord, 1), g.inputPin(warp, 1));

        uint32_t vor = g.addNode(NodeKind::Voronoi2D, 450, 70, "Island Cells");
        g.findNode(vor)->params.scale = 0.0042f;
        g.addLink(g.outputPin(warp, 0), g.inputPin(vor, 0));
        g.addLink(g.outputPin(warp, 1), g.inputPin(vor, 1));

        uint32_t islandShape = g.addNode(NodeKind::Remap, 670, 70, "Atoll Peaks");
        g.findNode(islandShape)->params.minVal = 0.0f;
        g.findNode(islandShape)->params.maxVal = 0.85f;
        g.findNode(islandShape)->params.outMin = 28.0f;
        g.findNode(islandShape)->params.outMax = -16.0f;
        g.addLink(g.outputPin(vor, 0), g.inputPin(islandShape, 0));

        uint32_t fbm = g.addNode(NodeKind::FBM2D, 450, 240, "Island Hills");
        g.findNode(fbm)->params.scale = 0.012f;
        g.findNode(fbm)->params.octaves = 4;
        g.addLink(g.outputPin(warp, 0), g.inputPin(fbm, 0));
        g.addLink(g.outputPin(warp, 1), g.inputPin(fbm, 1));

        uint32_t hillH = g.addNode(NodeKind::Remap, 670, 240, "Coast Relief");
        g.findNode(hillH)->params.outMin = -6.0f;
        g.findNode(hillH)->params.outMax = 14.0f;
        g.addLink(g.outputPin(fbm, 0), g.inputPin(hillH, 0));

        uint32_t totalH = g.addNode(NodeKind::Add, 900, 140, "Island Height");
        g.addLink(g.outputPin(islandShape, 0), g.inputPin(totalH, 0));
        g.addLink(g.outputPin(hillH, 0), g.inputPin(totalH, 1));

        uint32_t lushMask = g.addNode(NodeKind::HeightMask, 900, 300, "Above Beach");
        g.findNode(lushMask)->params.minVal = 2.4f;
        g.findNode(lushMask)->params.maxVal = 80.0f;
        g.findNode(lushMask)->params.smoothness = 1.5f;
        g.addLink(g.outputPin(totalH, 0), g.inputPin(lushMask, 0));

        uint32_t slopeM = g.addNode(NodeKind::SlopeMask, 900, 440, "Sea Cliffs");
        g.findNode(slopeM)->params.minVal = 0.78f;
        g.findNode(slopeM)->params.maxVal = 1.25f;

        uint32_t mBeach = matNode(7, 670, 400, "Beach Sand");
        uint32_t mGrass = matNode(0, 670, 490, "Meadow Grass");
        uint32_t mBasalt = matNode(5, 900, 560, "Volcanic Basalt");

        uint32_t blendCoast = g.addNode(NodeKind::MaterialBlend, 1130, 350, "Beach / Grass");
        g.addLink(g.outputPin(mBeach, 0), g.inputPin(blendCoast, 0));
        g.addLink(g.outputPin(mGrass, 0), g.inputPin(blendCoast, 1));
        g.addLink(g.outputPin(lushMask, 0), g.inputPin(blendCoast, 2));

        uint32_t blendCliff = g.addNode(NodeKind::MaterialBlend, 1340, 390, "Apply Basalt");
        g.addLink(g.outputPin(blendCoast, 0), g.inputPin(blendCliff, 0));
        g.addLink(g.outputPin(mBasalt, 0), g.inputPin(blendCliff, 1));
        g.addLink(g.outputPin(slopeM, 0), g.inputPin(blendCliff, 2));

        uint32_t waterC = constNode(0.0f, 1130, 170, "Ocean Level");
        uint32_t treesC = constNode(0.28f, 1130, 240, "Island Trees");

        uint32_t out = g.addNode(NodeKind::OutputTerrain, 1580, 210);
        g.addLink(g.outputPin(totalH, 0), g.inputPin(out, 0));
        g.addLink(g.outputPin(waterC, 0), g.inputPin(out, 1));
        g.addLink(g.outputPin(blendCliff, 0), g.inputPin(out, 3));
        g.addLink(g.outputPin(mBeach, 0), g.inputPin(out, 4));
        g.addLink(g.outputPin(mBasalt, 0), g.inputPin(out, 5));
        g.addLink(g.outputPin(treesC, 0), g.inputPin(out, 6));
    } else if (id == PresetId::EmeraldHighlands) { // EmeraldHighlands
        uint32_t coord = g.addNode(NodeKind::WorldCoord, 30, 150);
        uint32_t warp = g.addNode(NodeKind::DomainWarp2D, 220, 110, "Highland Warp");
        g.findNode(warp)->params.scale = 0.005f;
        g.findNode(warp)->params.warpAmp = 28.0f;
        g.findNode(warp)->params.octaves = 3;
        g.addLink(g.outputPin(coord, 0), g.inputPin(warp, 0));
        g.addLink(g.outputPin(coord, 1), g.inputPin(warp, 1));

        uint32_t hills = g.addNode(NodeKind::FBM2D, 450, 80, "Rolling Hills");
        g.findNode(hills)->params.scale = 0.0065f;
        g.findNode(hills)->params.octaves = 5;
        g.addLink(g.outputPin(warp, 0), g.inputPin(hills, 0));
        g.addLink(g.outputPin(warp, 1), g.inputPin(hills, 1));

        uint32_t hillH = g.addNode(NodeKind::Remap, 680, 80, "Highland Elev");
        g.findNode(hillH)->params.outMin = -4.0f;
        g.findNode(hillH)->params.outMax = 36.0f;
        g.addLink(g.outputPin(hills, 0), g.inputPin(hillH, 0));

        uint32_t caves = g.addNode(NodeKind::CaveNoise3D, 680, 240, "Cavern Overhangs");
        g.findNode(caves)->params.scale = 0.048f;
        g.findNode(caves)->params.minVal = 0.63f;
        g.addLink(g.outputPin(coord, 0), g.inputPin(caves, 0));
        g.addLink(g.outputPin(coord, 2), g.inputPin(caves, 1));
        g.addLink(g.outputPin(coord, 1), g.inputPin(caves, 2));

        uint32_t highMask = g.addNode(NodeKind::HeightMask, 910, 260, "Forest Canopy");
        g.findNode(highMask)->params.minVal = 12.0f;
        g.findNode(highMask)->params.maxVal = 60.0f;
        g.findNode(highMask)->params.smoothness = 4.0f;
        g.addLink(g.outputPin(hillH, 0), g.inputPin(highMask, 0));

        uint32_t slopeM = g.addNode(NodeKind::SlopeMask, 910, 410, "Mossy Outcrops");
        g.findNode(slopeM)->params.minVal = 0.72f;
        g.findNode(slopeM)->params.maxVal = 1.15f;

        uint32_t mMeadow = matNode(0, 680, 400, "Meadow Grass");
        uint32_t mMoss = matNode(1, 680, 490, "Forest Moss");
        uint32_t mMossRock = matNode(17, 910, 540, "Mossy Stone");
        uint32_t mDirt = matNode(3, 1130, 540, "Rich Topsoil");

        uint32_t blendG = g.addNode(NodeKind::MaterialBlend, 1130, 330, "Meadow / Forest");
        g.addLink(g.outputPin(mMeadow, 0), g.inputPin(blendG, 0));
        g.addLink(g.outputPin(mMoss, 0), g.inputPin(blendG, 1));
        g.addLink(g.outputPin(highMask, 0), g.inputPin(blendG, 2));

        uint32_t blendR = g.addNode(NodeKind::MaterialBlend, 1340, 370, "Apply Outcrops");
        g.addLink(g.outputPin(blendG, 0), g.inputPin(blendR, 0));
        g.addLink(g.outputPin(mMossRock, 0), g.inputPin(blendR, 1));
        g.addLink(g.outputPin(slopeM, 0), g.inputPin(blendR, 2));

        uint32_t waterC = constNode(-1.5f, 1130, 140, "Stream Level");
        uint32_t treesC = constNode(0.58f, 1130, 210, "Dense Forest");

        uint32_t out = g.addNode(NodeKind::OutputTerrain, 1580, 200);
        g.addLink(g.outputPin(hillH, 0), g.inputPin(out, 0));
        g.addLink(g.outputPin(waterC, 0), g.inputPin(out, 1));
        g.addLink(g.outputPin(caves, 0), g.inputPin(out, 2));
        g.addLink(g.outputPin(blendR, 0), g.inputPin(out, 3));
        g.addLink(g.outputPin(mDirt, 0), g.inputPin(out, 4));
        g.addLink(g.outputPin(mMossRock, 0), g.inputPin(out, 5));
        g.addLink(g.outputPin(treesC, 0), g.inputPin(out, 6));
    } else if (id == PresetId::Continents) {
        // Flagship Multi-Biome World: ClimateMap -> Continental Shelf Curve + BiomeBlend4
        // (Snowy Alpine, Emerald Forest, Redrock Mesas, Sand Beaches) -> ErosionDetail -> RiverCarve
        uint32_t coord = g.addNode(NodeKind::WorldCoord, -170, 260);
        uint32_t climate = g.addNode(NodeKind::ClimateMap, 40, 80, "World Climate");
        g.addLink(g.outputPin(coord, 0), g.inputPin(climate, 0));
        g.addLink(g.outputPin(coord, 1), g.inputPin(climate, 1));
        auto *cp = &g.findNode(climate)->params;
        cp->tempScale = 0.0020f;
        cp->moistScale = 0.0022f;
        cp->contScale = 0.0014f;
        cp->warpAmp = 75.0f;
        cp->seedOffset = 7;

        // Continental shelf curve: maps Continentalness [-1, 1] -> [0.15, 1.35] height multiplier
        uint32_t shelfCurve = g.addNode(NodeKind::Curve, 290, 40, "Continental Shelf");
        auto *scp = &g.findNode(shelfCurve)->params;
        scp->minVal = -1.0f;
        scp->maxVal = 1.0f;
        scp->curveCount = 5;
        scp->curveT = {0.0f, 0.22f, 0.45f, 0.72f, 1.0f, 1.0f};
        scp->curveV = {0.22f, 0.52f, 0.92f, 1.25f, 1.55f, 1.55f};
        g.addLink(g.outputPin(climate, 2), g.inputPin(shelfCurve, 0));

        // Biome 0 (Cold/Wet): Snowy Alpine Peaks
        uint32_t alpineN = g.addNode(NodeKind::RidgedNoise2D, 290, 210, "Alpine Ridges");
        g.addLink(g.outputPin(coord, 0), g.inputPin(alpineN, 0));
        g.addLink(g.outputPin(coord, 1), g.inputPin(alpineN, 1));
        g.findNode(alpineN)->params.scale = 0.0055f;
        g.findNode(alpineN)->params.octaves = 5;
        g.findNode(alpineN)->params.seedOffset = 11;
        uint32_t alpineH = g.addNode(NodeKind::Remap, 520, 210, "Alpine Height");
        g.findNode(alpineH)->params.minVal = 0.0f;
        g.findNode(alpineH)->params.maxVal = 1.0f;
        g.findNode(alpineH)->params.outMin = 14.0f;
        g.findNode(alpineH)->params.outMax = 76.0f;
        g.addLink(g.outputPin(alpineN, 0), g.inputPin(alpineH, 0));

        // Biome 1 (Temperate/Lush): Emerald Forest
        uint32_t forestN = g.addNode(NodeKind::FBM2D, 290, 350, "Forest Hills");
        g.addLink(g.outputPin(coord, 0), g.inputPin(forestN, 0));
        g.addLink(g.outputPin(coord, 1), g.inputPin(forestN, 1));
        g.findNode(forestN)->params.scale = 0.0065f;
        g.findNode(forestN)->params.octaves = 4;
        g.findNode(forestN)->params.seedOffset = 23;
        uint32_t forestH = g.addNode(NodeKind::Remap, 520, 350, "Forest Height");
        g.findNode(forestH)->params.minVal = 0.0f;
        g.findNode(forestH)->params.maxVal = 1.0f;
        g.findNode(forestH)->params.outMin = 3.0f;
        g.findNode(forestH)->params.outMax = 28.0f;
        g.addLink(g.outputPin(forestN, 0), g.inputPin(forestH, 0));

        // Biome 2 (Hot/Arid): Redrock Mesas
        uint32_t mesaN = g.addNode(NodeKind::FBM2D, 290, 490, "Mesa Base");
        g.addLink(g.outputPin(coord, 0), g.inputPin(mesaN, 0));
        g.addLink(g.outputPin(coord, 1), g.inputPin(mesaN, 1));
        g.findNode(mesaN)->params.scale = 0.0052f;
        g.findNode(mesaN)->params.octaves = 4;
        g.findNode(mesaN)->params.seedOffset = 41;
        uint32_t mesaR = g.addNode(NodeKind::Remap, 520, 490, "Mesa Range");
        g.findNode(mesaR)->params.minVal = 0.0f;
        g.findNode(mesaR)->params.maxVal = 1.0f;
        g.findNode(mesaR)->params.outMin = 4.0f;
        g.findNode(mesaR)->params.outMax = 46.0f;
        g.addLink(g.outputPin(mesaN, 0), g.inputPin(mesaR, 0));
        uint32_t mesaH = g.addNode(NodeKind::Terrace, 740, 490, "Mesa Terraces");
        g.findNode(mesaH)->params.steps = 5;
        g.findNode(mesaH)->params.minVal = 4.0f;
        g.findNode(mesaH)->params.maxVal = 46.0f;
        g.findNode(mesaH)->params.smoothness = 0.16f;
        g.addLink(g.outputPin(mesaR, 0), g.inputPin(mesaH, 0));

        // Biome 3 (Coastal/Lowland): Sand Beaches & Archipelago
        uint32_t coastN = g.addNode(NodeKind::FBM2D, 290, 630, "Coastal Dunes");
        g.addLink(g.outputPin(coord, 0), g.inputPin(coastN, 0));
        g.addLink(g.outputPin(coord, 1), g.inputPin(coastN, 1));
        g.findNode(coastN)->params.scale = 0.008f;
        g.findNode(coastN)->params.octaves = 3;
        g.findNode(coastN)->params.seedOffset = 59;
        uint32_t coastH = g.addNode(NodeKind::Remap, 520, 630, "Coast Height");
        g.findNode(coastH)->params.minVal = 0.0f;
        g.findNode(coastH)->params.maxVal = 1.0f;
        g.findNode(coastH)->params.outMin = -6.0f;
        g.findNode(coastH)->params.outMax = 9.0f;
        g.addLink(g.outputPin(coastN, 0), g.inputPin(coastH, 0));

        // Materials & tree densities for the 4 biomes
        uint32_t mSnow = matNode(9, 740, 640, "Alpine Snow");
        uint32_t mMeadow = matNode(0, 740, 710, "Meadow Grass");
        uint32_t mSandstone = matNode(6, 740, 780, "Redrock Sandstone");
        uint32_t mBeach = matNode(7, 740, 850, "Beach Sand");
        uint32_t mGravel = matNode(8, 1220, 600, "Riverbank Gravel");
        uint32_t mDirt = matNode(3, 1460, 600, "Topsoil");
        uint32_t mCliff = matNode(4, 1460, 670, "Cliff Limestone");

        uint32_t blend4 = g.addNode(NodeKind::BiomeBlend4, 980, 180, "Multi-Biome Blend");
        auto *bp = &g.findNode(blend4)->params;
        bp->biomeTemp = {0.20f, 0.48f, 0.82f, 0.62f};
        bp->biomeMoist = {0.72f, 0.80f, 0.20f, 0.45f};
        bp->sharpness = 18.0f;
        g.addLink(g.outputPin(climate, 0), g.inputPin(blend4, 0));
        g.addLink(g.outputPin(climate, 1), g.inputPin(blend4, 1));
        g.addLink(g.outputPin(alpineH, 0), g.inputPin(blend4, 2));
        g.addLink(g.outputPin(forestH, 0), g.inputPin(blend4, 3));
        g.addLink(g.outputPin(mesaH, 0), g.inputPin(blend4, 4));
        g.addLink(g.outputPin(coastH, 0), g.inputPin(blend4, 5));
        g.addLink(g.outputPin(mSnow, 0), g.inputPin(blend4, 6));
        g.addLink(g.outputPin(mMeadow, 0), g.inputPin(blend4, 7));
        g.addLink(g.outputPin(mSandstone, 0), g.inputPin(blend4, 8));
        g.addLink(g.outputPin(mBeach, 0), g.inputPin(blend4, 9));

        // Modulate biome height by continental shelf curve
        uint32_t contMul = g.addNode(NodeKind::Mul, 1220, 100, "Apply Continent Shelf");
        g.addLink(g.outputPin(blend4, 0), g.inputPin(contMul, 0));
        g.addLink(g.outputPin(shelfCurve, 0), g.inputPin(contMul, 1));

        // Analytical hydraulic/thermal erosion gullies
        uint32_t erosion = g.addNode(NodeKind::ErosionDetail, 1440, 100, "Hydraulic Erosion");
        auto *ep = &g.findNode(erosion)->params;
        ep->scale = 0.015f;
        ep->strength = 9.0f;
        ep->ridgeSharpness = 1.45f;
        ep->talusBias = 0.42f;
        ep->octaves = 4;
        ep->seedOffset = 31;
        g.addLink(g.outputPin(contMul, 0), g.inputPin(erosion, 2));

        // Meandering river valleys carving down below sea level
        uint32_t waterC = constNode(0.0f, 1220, 260, "Sea Level");
        uint32_t river = g.addNode(NodeKind::RiverCarve, 1660, 100, "Meandering Rivers");
        auto *rp = &g.findNode(river)->params;
        rp->scale = 0.0028f;
        rp->warpAmp = 64.0f;
        rp->riverWidth = 0.075f;
        rp->riverDepth = 14.0f;
        rp->smoothness = 0.48f;
        rp->seedOffset = 19;
        g.addLink(g.outputPin(erosion, 0), g.inputPin(river, 2));
        g.addLink(g.outputPin(waterC, 0), g.inputPin(river, 3));

        // Blend riverbank gravel/sand along carved channels + snow on high peaks
        uint32_t riverMat = g.addNode(NodeKind::MaterialBlend, 1660, 340, "Riverbank Gravel");
        g.findNode(riverMat)->params.value = 0.25f;
        g.addLink(g.outputPin(blend4, 1), g.inputPin(riverMat, 0));
        g.addLink(g.outputPin(mGravel, 0), g.inputPin(riverMat, 1));
        g.addLink(g.outputPin(river, 1), g.inputPin(riverMat, 2));

        uint32_t highSnow = g.addNode(NodeKind::HeightMask, 1660, 490, "High Snowline");
        g.findNode(highSnow)->params.minVal = 40.0f;
        g.findNode(highSnow)->params.maxVal = 120.0f;
        g.findNode(highSnow)->params.smoothness = 6.0f;
        g.addLink(g.outputPin(river, 0), g.inputPin(highSnow, 0));

        uint32_t finalMat = g.addNode(NodeKind::MaterialBlend, 1890, 360, "Snow Caps");
        g.findNode(finalMat)->params.value = 0.45f;
        g.addLink(g.outputPin(riverMat, 0), g.inputPin(finalMat, 0));
        g.addLink(g.outputPin(mSnow, 0), g.inputPin(finalMat, 1));
        g.addLink(g.outputPin(highSnow, 0), g.inputPin(finalMat, 2));

        uint32_t out = g.addNode(NodeKind::OutputTerrain, 2120, 180);
        g.addLink(g.outputPin(river, 0), g.inputPin(out, 0));
        g.addLink(g.outputPin(waterC, 0), g.inputPin(out, 1));
        g.addLink(g.outputPin(finalMat, 0), g.inputPin(out, 3));
        g.addLink(g.outputPin(mDirt, 0), g.inputPin(out, 4));
        g.addLink(g.outputPin(mCliff, 0), g.inputPin(out, 5));
        g.addLink(g.outputPin(blend4, 2), g.inputPin(out, 6));

        // Rich custom-tuned palette for Continents
        g.useCustomPalette = true;
        // 0: vibrant emerald meadow
        g.palette[0].base_color[0] = 0.13f; g.palette[0].base_color[1] = 0.42f; g.palette[0].base_color[2] = 0.11f;
        // 6: warm terracotta redrock
        g.palette[6].base_color[0] = 0.62f; g.palette[6].base_color[1] = 0.25f; g.palette[6].base_color[2] = 0.12f;
        // 7: golden coastal sand
        g.palette[7].base_color[0] = 0.72f; g.palette[7].base_color[1] = 0.60f; g.palette[7].base_color[2] = 0.34f;
        // 8: cool wet river gravel
        g.palette[8].base_color[0] = 0.26f; g.palette[8].base_color[1] = 0.28f; g.palette[8].base_color[2] = 0.30f;
        g.palette[8].roughness = 0.62f;
        // 9: crisp glacial snow
        g.palette[9].base_color[0] = 0.88f; g.palette[9].base_color[1] = 0.92f; g.palette[9].base_color[2] = 0.98f;
        g.palette[9].roughness = 0.48f;
        // 20: deep turquoise ocean/river water
        g.palette[20].base_color[0] = 0.04f; g.palette[20].base_color[1] = 0.32f; g.palette[20].base_color[2] = 0.44f;
        g.palette[20].roughness = 0.08f;
    }

    return g;
}

} // namespace engine::graph

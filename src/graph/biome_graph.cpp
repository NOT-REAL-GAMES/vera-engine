#include "graph/biome_graph.hpp"
#include <algorithm>
#include <cctype>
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
    {NodeKind::HeightMask, "HeightMask", "Height Mask", NodeCategory::Biome},
    {NodeKind::SlopeMask, "SlopeMask", "Slope Mask", NodeCategory::Biome},
    {NodeKind::MaterialBlend, "MaterialBlend", "Material Blend", NodeCategory::Biome},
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

void BiomeGraph::clear() {
    nodes.clear();
    links.clear();
    nextNodeId = 1;
    nextPinId = 1;
    nextLinkId = 1;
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
    case NodeKind::MaterialBlend:
        n.params.value = 0.5f; // threshold
        addIn("Mat A", PinType::Material, 0.0f);
        addIn("Mat B", PinType::Material, 4.0f);
        addIn("Mask", PinType::Float, 0.0f);
        addOut("Mat", PinType::Material);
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
    } else { // EmeraldHighlands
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
    }

    return g;
}

} // namespace engine::graph

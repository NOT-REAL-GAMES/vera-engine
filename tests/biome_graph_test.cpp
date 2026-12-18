#include "graph/biome_compiler.hpp"
#include "graph/biome_graph.hpp"
#include "graph/biome_json.hpp"
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>

using namespace engine::graph;

namespace {

void require(bool cond, const char *msg) {
    if (!cond) throw std::runtime_error(msg);
}

void testCycleRejection() {
    BiomeGraph g;
    uint32_t a = g.addNode(NodeKind::Add);
    uint32_t b = g.addNode(NodeKind::Mul);
    uint32_t c = g.addNode(NodeKind::Clamp);

    // Self-loop must be rejected
    require(g.addLink(g.outputPin(a, 0), g.inputPin(a, 0)) == 0, "Self-loop was not rejected");

    // Valid chain a -> b -> c
    require(g.addLink(g.outputPin(a, 0), g.inputPin(b, 0)) != 0, "Valid link a->b failed");
    require(g.addLink(g.outputPin(b, 0), g.inputPin(c, 0)) != 0, "Valid link b->c failed");

    // Cycle c -> a must be rejected
    require(g.addLink(g.outputPin(c, 0), g.inputPin(a, 0)) == 0, "3-node cycle c->a was not rejected");
    // Type mismatch (Material -> Float) must be rejected
    uint32_t mat = g.addNode(NodeKind::MaterialId);
    require(g.addLink(g.outputPin(mat, 0), g.inputPin(a, 0)) == 0, "Type mismatch link was not rejected");

    std::printf("testCycleRejection: PASSED\n");
}

void testTopoSortAndEval() {
    // Build ((10 + 5) * 2) - 4 = 26
    BiomeGraph g;
    uint32_t c10 = g.addNode(NodeKind::Constant); g.findNode(c10)->params.value = 10.0f;
    uint32_t c5 = g.addNode(NodeKind::Constant);  g.findNode(c5)->params.value = 5.0f;
    uint32_t c2 = g.addNode(NodeKind::Constant);  g.findNode(c2)->params.value = 2.0f;
    uint32_t c4 = g.addNode(NodeKind::Constant);  g.findNode(c4)->params.value = 4.0f;
    uint32_t add = g.addNode(NodeKind::Add);
    uint32_t mul = g.addNode(NodeKind::Mul);
    uint32_t sub = g.addNode(NodeKind::Sub);
    uint32_t out = g.addNode(NodeKind::OutputTerrain);

    g.addLink(g.outputPin(c10), g.inputPin(add, 0));
    g.addLink(g.outputPin(c5), g.inputPin(add, 1));
    g.addLink(g.outputPin(add), g.inputPin(mul, 0));
    g.addLink(g.outputPin(c2), g.inputPin(mul, 1));
    g.addLink(g.outputPin(mul), g.inputPin(sub, 0));
    g.addLink(g.outputPin(c4), g.inputPin(sub, 1));
    g.addLink(g.outputPin(sub), g.inputPin(out, 0));

    auto cg = compileBiomeGraph(g, 1);
    require(cg && cg->valid, "Failed to compile arithmetic graph");
    float h = cg->evalHeightOnly(12.5f, -33.0f);
    require(std::abs(h - 26.0f) < 1e-4f, "Expected height == 26.0");
    std::printf("testTopoSortAndEval: PASSED (h=%.3f)\n", h);
}

void testPresetsAndJsonRoundTrip() {
    for (int pi = 0; pi < int(PresetId::Count); ++pi) {
        PresetId pid = PresetId(pi);
        BiomeGraph orig = makePreset(pid, 4242);
        std::string json = serializeBiomeGraphJson(orig);

        BiomeGraph loaded;
        std::string err;
        require(deserializeBiomeGraphJson(json, loaded, &err), ("JSON load failed: " + err).c_str());
        require(loaded.nodes.size() == orig.nodes.size(), "Node count mismatch after JSON round-trip");
        require(loaded.links.size() == orig.links.size(), "Link count mismatch after JSON round-trip");

        auto cOrig = compileBiomeGraph(orig, 1);
        auto cLoad = compileBiomeGraph(loaded, 2);
        require(cOrig && cOrig->valid && cLoad && cLoad->valid, "Preset compile failed");

        float minH = 1e9f, maxH = -1e9f;
        for (int iz = -4; iz <= 4; ++iz) {
            for (int ix = -4; ix <= 4; ++ix) {
                float x = float(ix) * 37.5f;
                float z = float(iz) * 41.25f;
                VeraVoxelColumn a = cOrig->evalColumn(x, z);
                VeraVoxelColumn b = cLoad->evalColumn(x, z);
                require(std::isfinite(a.height) && std::isfinite(b.height), "Non-finite height");
                require(std::abs(a.height - b.height) < 1e-3f, "Height parity mismatch after JSON round-trip");
                require(a.surface_mat == b.surface_mat, "Surface material mismatch after JSON round-trip");
                minH = std::min(minH, a.height);
                maxH = std::max(maxH, a.height);
            }
        }
        require((maxH - minH) > 3.0f, "Preset terrain appears flat/degenerate");
        std::printf("preset '%s': PASSED (nodes=%zu links=%zu height=[%.1f, %.1f]m)\n",
                    presetName(pid), orig.nodes.size(), orig.links.size(), minH, maxH);
    }
}

} // namespace

int main() {
    try {
        testCycleRejection();
        testTopoSortAndEval();
        testPresetsAndJsonRoundTrip();
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "biome-graph-test FAILED: %s\n", e.what());
        return 1;
    }
}

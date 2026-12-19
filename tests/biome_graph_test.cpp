#include "core/asset_import.hpp"
#include "graph/biome_compiler.hpp"
#include "graph/biome_graph.hpp"
#include "graph/biome_json.hpp"
#include "graph/project_config.hpp"
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <stdexcept>
#include <string>

using namespace engine::graph;

namespace {

void require(bool cond, const char *msg) {
    if (!cond) throw std::runtime_error(msg);
}

void require(bool cond, const std::string &msg) {
    require(cond, msg.c_str());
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
        require(loaded.useCustomPalette == orig.useCustomPalette, "useCustomPalette mismatch after JSON round-trip");
        if (orig.useCustomPalette) {
            for (size_t i = 0; i < orig.palette.size(); ++i) {
                require(std::abs(loaded.palette[i].base_color[0] - orig.palette[i].base_color[0]) < 1e-4f, "Palette R mismatch");
                require(std::abs(loaded.palette[i].roughness - orig.palette[i].roughness) < 1e-4f, "Palette roughness mismatch");
            }
        }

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

void testMilestone2Nodes() {
    // 1. Curve monotonicity, control-point interpolation, and endpoint clamping
    NodeParams cp{};
    cp.minVal = -1.0f;
    cp.maxVal = 1.0f;
    cp.curveCount = 5;
    cp.curveT = {0.0f, 0.25f, 0.50f, 0.75f, 1.0f, 1.0f};
    cp.curveV = {0.10f, 0.20f, 0.65f, 0.90f, 1.25f, 1.25f};
    require(std::abs(evalMonotonicCurve(cp, -2.0f) - 0.10f) < 1e-5f, "Curve low clamp failed");
    require(std::abs(evalMonotonicCurve(cp,  2.0f) - 1.25f) < 1e-5f, "Curve high clamp failed");
    require(std::abs(evalMonotonicCurve(cp,  0.0f) - 0.65f) < 1e-4f, "Curve midpoint interpolation failed");
    float prev = -1e9f;
    for (int i = 0; i <= 100; ++i) {
        float x = -1.0f + 2.0f * (float(i) / 100.0f);
        float y = evalMonotonicCurve(cp, x);
        require(y >= prev - 1e-5f, "Monotonic curve overshot / decreased!");
        prev = y;
    }

    // 2. ClimateMap + BiomeBlend4 + ErosionDetail + RiverCarve via Continents preset
    BiomeGraph cont = makePreset(PresetId::Continents, 1337);
    require(cont.useCustomPalette, "Continents preset should enable custom palette");
    auto cg = compileBiomeGraph(cont, 1);
    require(cg && cg->valid, "Continents preset compile failed");

    bool sawWater = false, sawHighPeak = false;
    uint32_t matMask = 0;
    for (int iz = -12; iz <= 12; ++iz) {
        for (int ix = -12; ix <= 12; ++ix) {
            VeraVoxelColumn c = cg->evalColumn(float(ix) * 85.0f, float(iz) * 85.0f);
            require(std::isfinite(c.height) && std::isfinite(c.slope), "Non-finite Continents column");
            if (c.height < c.water_level) sawWater = true;
            if (c.height > 32.0f) sawHighPeak = true;
            matMask |= (1u << (c.surface_mat % 24u));
        }
    }
    int distinctMats = __builtin_popcount(matMask);
    require(sawWater, "Continents should have carved rivers or sea below water level");
    require(sawHighPeak, "Continents should have elevated mountain peaks");
    require(distinctMats >= 3, "Continents should span at least 3 distinct surface biome materials");

    // 3. Isolated RiverCarve test: carved height must be <= input height
    BiomeGraph rg;
    uint32_t baseH = rg.addNode(NodeKind::Constant, 0, 0);
    rg.findNode(baseH)->params.value = 18.0f;
    uint32_t wl = rg.addNode(NodeKind::Constant, 0, 60);
    rg.findNode(wl)->params.value = 0.0f;
    uint32_t riv = rg.addNode(NodeKind::RiverCarve, 120, 0);
    rg.findNode(riv)->params.riverWidth = 0.12f;
    rg.findNode(riv)->params.riverDepth = 14.0f;
    rg.addLink(rg.outputPin(baseH, 0), rg.inputPin(riv, 2));
    rg.addLink(rg.outputPin(wl, 0), rg.inputPin(riv, 3));
    uint32_t rout = rg.addNode(NodeKind::OutputTerrain, 260, 0);
    rg.addLink(rg.outputPin(riv, 0), rg.inputPin(rout, 0));
    rg.addLink(rg.outputPin(wl, 0), rg.inputPin(rout, 1));
    auto cr = compileBiomeGraph(rg, 1);
    require(cr && cr->valid, "RiverCarve graph compile failed");
    bool carvedAny = false;
    for (int i = 0; i < 60; ++i) {
        float h = cr->evalHeightOnly(float(i) * 28.0f, float(i) * 19.0f);
        require(h <= 18.001f, "RiverCarve raised terrain above input height");
        if (h < 10.0f) carvedAny = true;
    }
    require(carvedAny, "RiverCarve did not carve any channel across 60 samples");

    // 4. Backward-compatible M1 JSON without palette field
    std::string m1Json = R"({"version":1,"name":"Legacy M1","seed":99,"nodes":[{"id":1,"kind":"Constant","label":"H","pos":[0,0],"params":{"value":12.0}},{"id":2,"kind":"OutputTerrain","label":"Out","pos":[100,0],"params":{}}],"links":[{"fromNode":1,"fromSlot":0,"toNode":2,"toSlot":0}]})";
    BiomeGraph legacy;
    std::string err;
    require(deserializeBiomeGraphJson(m1Json, legacy, &err), ("Legacy M1 JSON failed: " + err).c_str());
    require(!legacy.useCustomPalette, "Legacy JSON without palette should keep useCustomPalette == false");
    auto cLeg = compileBiomeGraph(legacy, 1);
    require(cLeg && cLeg->valid && std::abs(cLeg->evalHeightOnly(0, 0) - 12.0f) < 1e-4f, "Legacy JSON eval failed");

    std::printf("testMilestone2Nodes: PASSED (distinctContinentsMats=%d)\n", distinctMats);
}


void testProjectConfig() {
    namespace fs = std::filesystem;
    // 1. Full manifest parsing
    ProjectConfig cfg;
    cfg.projectDir = "/tmp/whatever";
    std::string err;
    const std::string full = R"({
      "name": "Merun",
      "version": 1,
      "biomes_dir": "biomes",
      "palettes_dir": "palettes",
      "worlds_dir": "worlds",
      "assets_dir": "assets",
      "default_biome": "biomes/merun_overworld.json"
    })";
    require(parseProjectConfigJson(full, cfg, &err), ("Full project.json parse failed: " + err).c_str());
    require(cfg.name == "Merun", "project name mismatch");
    require(cfg.version == 1, "project version mismatch");
    require(cfg.defaultBiome == "biomes/merun_overworld.json", "default_biome mismatch");
    require(cfg.projectDir == fs::path("/tmp/whatever"), "projectDir should be preserved by parser");

    // 2. Minimal manifest: defaults for directories
    ProjectConfig minimal;
    minimal.name = "FallbackName";
    require(parseProjectConfigJson(R"({"version": 2})", minimal, &err), "Minimal project.json parse failed");
    require(minimal.biomesDir == "biomes" && minimal.palettesDir == "palettes" && minimal.worldsDir == "worlds" &&
                minimal.assetsDir == "assets",
            "Missing directory fields should keep defaults");
    require(minimal.name == "FallbackName", "Missing name should keep caller default");
    require(minimal.version == 2 && minimal.defaultBiome.empty(), "Minimal manifest version/default_biome mismatch");

    require(!minimal.hasModuleList && minimal.usesModule("voxel") && minimal.usesModule("biome"),
            "A manifest without a modules list should allow every module");

    // 2b. Version 2 manifest: module list and default scene
    ProjectConfig v2;
    v2.projectDir = "/tmp/game";
    require(parseProjectConfigJson(R"({"version":2,"modules":["scene"],"default_scene":"assets/town.vera"})", v2, &err),
            ("Version 2 project.json parse failed: " + err).c_str());
    require(v2.hasModuleList && v2.usesModule("scene") && !v2.usesModule("voxel") && !v2.usesModule("biome"),
            "modules list should switch off unlisted modules");
    require(v2.defaultScenePath() == fs::path("/tmp/game/assets/town.vera"), "default_scene path mismatch");
    ProjectConfig badModules;
    require(!parseProjectConfigJson(R"({"modules":"scene"})", badModules, &err), "Non-array modules should be rejected");

    // 3. Custom directory names
    ProjectConfig custom;
    require(parseProjectConfigJson(R"({"name":"Custom","biomes_dir":"content/biomes"})", custom, &err),
            "Custom dirs parse failed");
    require(custom.biomesDir == "content/biomes", "Custom biomes_dir not applied");

    // 4. Invalid manifests rejected
    ProjectConfig bad;
    require(!parseProjectConfigJson("{ \"name\": ", bad, &err), "Truncated JSON should fail");
    require(!parseProjectConfigJson("[1, 2]", bad, &err), "Non-object root should fail");
    require(!parseProjectConfigJson(R"({"name": 5})", bad, &err), "Non-string name should fail");
    require(!parseProjectConfigJson(R"({"name": "X"} trailing)", bad, &err), "Trailing garbage should fail");

    // 5. Filesystem load + listProjectBiomes on a temporary project
    const fs::path root = fs::temp_directory_path() / ("vera_engine_project_test_" + std::to_string(
                              std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root / "biomes");
    {
        std::ofstream ofs(root / "project.json");
        ofs << full;
    }
    for (const char *f : {"zeta.json", "merun_overworld.json", "alpha.json", "notes.txt"}) {
        std::ofstream ofs(root / "biomes" / f);
        ofs << "{}";
    }
    fs::create_directories(root / "biomes" / "nested.json"); // directory named *.json must be ignored

    ProjectConfig loaded;
    require(loadProjectConfig(root, loaded, &err), ("loadProjectConfig failed: " + err).c_str());
    require(loaded.name == "Merun", "Loaded project name mismatch");
    require(loaded.projectDir.is_absolute(), "Loaded projectDir should be absolute");
    require(loaded.defaultBiomePath() == (loaded.projectDir / "biomes/merun_overworld.json").lexically_normal(),
            "defaultBiomePath mismatch");
    require(loaded.biomeFilePath("x.json") == (loaded.projectDir / "biomes/x.json").lexically_normal(),
            "biomeFilePath mismatch");

    auto biomes = listProjectBiomes(loaded);
    require(biomes.size() == 3, "listProjectBiomes should return exactly the 3 .json files");
    require(biomes[0].filename() == "alpha.json" && biomes[1].filename() == "merun_overworld.json" &&
                biomes[2].filename() == "zeta.json",
            "listProjectBiomes should be sorted by filename");

    // 6. Missing manifest / missing directory errors
    ProjectConfig missing;
    require(!loadProjectConfig(root / "biomes", missing, &err) && !err.empty(), "Missing project.json should fail");
    require(!loadProjectConfig(root / "does_not_exist", missing, &err) && !err.empty(), "Missing dir should fail");

    // 7. Project without a biomes directory lists nothing (no throw)
    fs::remove_all(root / "biomes");
    require(listProjectBiomes(loaded).empty(), "Missing biomes dir should list nothing");
    fs::remove_all(root);

    std::printf("testProjectConfig: PASSED (biomes listed=%zu)\n", biomes.size());
}

void testDefaultSceneEditAndImport() {
    using namespace engine::core;
    namespace fs = std::filesystem;
    // Editing default_scene keeps the rest of the manifest and still parses.
    const std::string manifest = "{\n  \"name\": \"Demo\",\n  \"assets_dir\": \"assets\"\n}\n";
    ProjectConfig cfg;
    std::string err;
    const std::string added = withDefaultScene(manifest, "assets/town.vera");
    require(parseProjectConfigJson(added, cfg, &err), "Manifest with added default_scene should parse: " + err);
    require(cfg.defaultScene == "assets/town.vera" && cfg.name == "Demo", "default_scene should be added");
    const std::string replaced = withDefaultScene(added, "assets/a \"b\".vera");
    cfg = {};
    require(parseProjectConfigJson(replaced, cfg, &err), "Manifest with replaced default_scene should parse: " + err);
    require(cfg.defaultScene == "assets/a \"b\".vera" && cfg.name == "Demo", "default_scene should be replaced");
    cfg = {};
    require(parseProjectConfigJson(withDefaultScene(replaced, ""), cfg, &err) && cfg.defaultScene.empty(),
            "default_scene should clear");
    cfg = {};
    require(parseProjectConfigJson(withDefaultScene("{}", "x.vera"), cfg, &err) && cfg.defaultScene == "x.vera",
            "default_scene should be added to an empty manifest");

    // On disk, and importing a pack copies it into the project's assets folder.
    const fs::path root = fs::temp_directory_path() / "vera_engine_import_test";
    fs::remove_all(root);
    fs::create_directories(root / "outside");
    { std::ofstream(root / "project.json") << manifest; }
    { std::ofstream(root / "outside" / "model.vera", std::ios::binary) << "pack-bytes"; }
    require(setProjectDefaultScene(root, "assets/model.vera", &err), "setProjectDefaultScene failed: " + err);
    ProjectConfig loaded;
    require(loadProjectConfig(root, loaded, &err), "Edited manifest should load: " + err);
    require(loaded.defaultScene == "assets/model.vera", "default_scene should be saved");

    require(isImportableAsset("a.GLB") && isImportableAsset("b.vera") && !isImportableAsset("c.png"),
            "Importable file types");
    const AssetImportResult r = importAsset(root / "outside" / "model.vera", loaded.assetsPath());
    require(r.ok, "Importing a pack should copy it: " + r.log);
    require(fs::equivalent(r.output, root / "assets" / "model.vera"), "Pack should land in the assets folder");
    const auto packs = listScenePacks(loaded.assetsPath());
    require(packs.size() == 1, "Imported pack should be listed");
    require(!importAsset(root / "outside" / "missing.glb", loaded.assetsPath()).ok, "Missing file should fail");
    require(!importAsset(root / "project.json", loaded.assetsPath()).ok, "Unsupported type should fail");
    fs::remove_all(root);
    std::printf("testDefaultSceneEditAndImport: PASSED\n");
}

} // namespace

int main() {
    try {
        testCycleRejection();
        testTopoSortAndEval();
        testPresetsAndJsonRoundTrip();
        testMilestone2Nodes();
        testProjectConfig();
        testDefaultSceneEditAndImport();
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "biome-graph-test FAILED: %s\n", e.what());
        return 1;
    }
}

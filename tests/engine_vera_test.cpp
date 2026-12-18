#include "graph/biome_compiler.hpp"
#include "graph/biome_graph.hpp"
#include <vera/vera.hpp>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>

using namespace engine::graph;

int main() {
    try {
        // 1. Compile Alpine Peaks and attach to Vera via vera_set_voxel_generator
        BiomeGraph gAlpine = makePreset(PresetId::AlpinePeaks, 1337);
        auto cAlpine = compileBiomeGraph(gAlpine, 1);
        if (!cAlpine || !cAlpine->valid)
            throw std::runtime_error("Failed to compile Alpine Peaks");

        VeraConfig cfg = vera_default_config();
        cfg.width = 480;
        cfg.height = 270;
        cfg.scene = "voxels:1337";
        cfg.flags = VERA_DEFERRED | VERA_DAYLIGHT | VERA_RESIDENT;
        vera::Renderer renderer(cfg);

        auto capture = [&](std::vector<uint32_t> &pix, std::vector<float> &dep) {
            VeraFrame f = vera_default_frame();
            f.work = VERA_WORLD;
            f.effects = 0;
            f.capture = 1;
            f.camera_cut = 1;
            f.manual_camera = 1;
            f.eye[0] = 0.0f; f.eye[1] = 56.0f; f.eye[2] = 120.0f;
            f.target[0] = 0.0f; f.target[1] = 18.0f; f.target[2] = -220.0f;
            VeraTicket t = renderer.render(f);
            renderer.wait(t.value);
            size_t n = size_t(cfg.width) * cfg.height;
            pix.resize(n);
            dep.resize(n);
            if (!vera_read(renderer.get(), t.value, pix.data(), dep.data(), n))
                throw std::runtime_error(std::string("vera_read failed: ") + vera_error());
        };

        VeraVoxelGenerator gen1 = cAlpine->asVeraGenerator();
        renderer.setVoxelGenerator(&gen1);

        std::vector<uint32_t> pix1, pix2;
        std::vector<float> dep1, dep2;
        capture(pix1, dep1);

        // 2. Switch live to Redrock Mesas and push new compiled generator
        BiomeGraph gMesas = makePreset(PresetId::RedrockMesas, 1337);
        auto cMesas = compileBiomeGraph(gMesas, 2);
        if (!cMesas || !cMesas->valid)
            throw std::runtime_error("Failed to compile Redrock Mesas");

        VeraVoxelGenerator gen2 = cMesas->asVeraGenerator();
        renderer.setVoxelGenerator(&gen2);
        capture(pix2, dep2);

        // 3. Switch live to Continents multi-biome preset + custom palette, then live-tint palette
        //    WITHOUT calling vera_rebuild_voxel_world or setVoxelGenerator!
        BiomeGraph gCont = makePreset(PresetId::Continents, 1337);
        auto cCont = compileBiomeGraph(gCont, 3);
        if (!cCont || !cCont->valid)
            throw std::runtime_error("Failed to compile Continents");
        VeraVoxelGenerator gen3 = cCont->asVeraGenerator();
        renderer.setVoxelGenerator(&gen3);
        renderer.setVoxelPalette(gCont.palette);

        std::vector<uint32_t> pixCont, pixTinted;
        std::vector<float> depCont, depTinted;
        capture(pixCont, depCont);

        auto tintedPal = gCont.palette;
        for (auto &m : tintedPal) {
            m.base_color[0] = 0.82f;
            m.base_color[1] = 0.14f;
            m.base_color[2] = 0.68f;
        }
        renderer.setVoxelPalette(tintedPal); // zero brick rebuild!
        capture(pixTinted, depTinted);

        renderer.setVoxelPalette({}); // reset to default
        uint32_t valErr = vera_validation_errors(renderer.get());
        renderer.setVoxelGenerator(nullptr);

        uint32_t nanD = 0, hits1 = 0, hits2 = 0, rgbDiff = 0, depthDiff = 0;
        for (size_t i = 0; i < pix1.size(); ++i) {
            if (!std::isfinite(dep1[i]) || !std::isfinite(dep2[i])) ++nanD;
            if (dep1[i] < 0.9999f) ++hits1;
            if (dep2[i] < 0.9999f) ++hits2;
            if (pix1[i] != pix2[i]) ++rgbDiff;
            if (std::abs(dep1[i] - dep2[i]) > 1e-4f) ++depthDiff;
        }

        std::printf("engine-vera-test: %ux%u hits1=%u hits2=%u rgbDiff=%u depthDiff=%u nanDepth=%u valErr=%u\n",
                    cfg.width, cfg.height, hits1, hits2, rgbDiff, depthDiff, nanD, valErr);
        if (valErr != 0) throw std::runtime_error("Vulkan validation errors detected");
        if (nanD != 0) throw std::runtime_error("NaN depth values detected");
        if (hits1 < pix1.size() / 6 || hits2 < pix2.size() / 6)
            throw std::runtime_error("Degenerate empty render");
        if (rgbDiff < pix1.size() / 5 || depthDiff < pix1.size() / 6)
            throw std::runtime_error("Switching from Alpine Peaks to Redrock Mesas did not change output enough");

        uint32_t contNan = 0, contHits = 0, palRgbDiff = 0, palDepthDiff = 0;
        for (size_t i = 0; i < pixCont.size(); ++i) {
            if (!std::isfinite(depCont[i]) || !std::isfinite(depTinted[i])) ++contNan;
            if (depCont[i] < 0.9999f) ++contHits;
            if (pixCont[i] != pixTinted[i]) ++palRgbDiff;
            if (std::abs(depCont[i] - depTinted[i]) > 1e-5f) ++palDepthDiff;
        }
        std::printf("engine-vera-test [continents+palette]: hits=%u palRgbDiff=%u palDepthDiff=%u nanDepth=%u\n",
                    contHits, palRgbDiff, palDepthDiff, contNan);
        if (contNan != 0) throw std::runtime_error("NaN depth values in Continents/palette render");
        if (contHits < pixCont.size() / 6) throw std::runtime_error("Degenerate Continents render");
        if (palRgbDiff < pixCont.size() / 5) throw std::runtime_error("Live palette swap did not change pixels enough");
        if (palDepthDiff != 0) throw std::runtime_error("Live palette swap unexpectedly changed geometry depth");
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "engine-vera-test FAILED: %s\n", e.what());
        return 1;
    }
}

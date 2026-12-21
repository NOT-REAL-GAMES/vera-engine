#include "modules/biome/biome_module.hpp"
#include "core/imgui_overlay.hpp"
#include "graph/biome_compiler.hpp"
#include "graph/biome_json.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <stdexcept>

namespace engine::biome {
namespace {
using namespace engine::graph;
using Clock = std::chrono::steady_clock;

bool parseVec3(const char *s, float out[3]) {
    return std::sscanf(s, "%f,%f,%f", &out[0], &out[1], &out[2]) == 3;
}

// A preset name or a graph JSON path.
BiomeGraph loadGraph(const std::string &spec, uint64_t seed) {
    if (auto p = presetFromString(spec))
        return makePreset(*p, seed);
    BiomeGraph g;
    std::string err;
    if (loadBiomeGraphFile(spec, g, &err))
        return g;
    throw std::runtime_error("Unknown preset or unreadable graph file '" + spec + "': " + err);
}

std::string fileStemForGraph(const BiomeGraph &g) {
    std::string stem;
    for (char c : g.name)
        stem.push_back(std::isalnum(static_cast<unsigned char>(c)) ? char(std::tolower(static_cast<unsigned char>(c))) : '_');
    while (!stem.empty() && stem.back() == '_') stem.pop_back();
    return (stem.empty() ? std::string("biome") : stem) + ".json";
}
} // namespace

bool BiomeModule::parseArg(core::ArgCursor &c) {
    const std::string a = c.current();
    if (a == "--preset") {
        presetName_ = c.next();
        presetExplicit_ = true;
        voxel_.requestWorld();
    } else if (a == "--graph") {
        graphFile_ = c.next();
        voxel_.requestWorld();
    } else if (a == "--export-preset") {
        c.need(2);
        exportPreset_ = true;
        exportPresetName_ = c.next();
        exportOut_ = c.next();
    } else if (a == "--palette-tint") {
        hasPaletteTint_ = parseVec3(c.next(), paletteTint_);
    } else {
        return false;
    }
    return true;
}

std::string BiomeModule::helpText() const {
    return "  --preset NAME                alpine | redrock | archipelago | emerald | continents\n"
           "  --graph FILE.json            Load a saved biome node graph JSON\n"
           "                               Startup priority: --graph > --preset > project default_biome.\n"
           "                               With none of these and no --scene, the editor opens an empty scene\n"
           "  --export-preset PRESET OUT.json  Write a built-in preset graph to a JSON file and exit\n"
           "  --headless-render TARGET     TARGET = preset name | graph .json | 'project' (--project default biome)\n"
           "  --palette-tint r,g,b         Multiply the palette base colors in a headless render\n";
}

std::optional<int> BiomeModule::runCommand(const core::AppOptions &o) {
    if (!exportPreset_)
        return std::nullopt;
    auto p = presetFromString(exportPresetName_);
    if (!p)
        throw std::runtime_error("--export-preset: unknown preset '" + exportPresetName_ + "'");
    BiomeGraph g = makePreset(*p, o.seed);
    std::filesystem::path out(exportOut_);
    std::error_code ec;
    if (out.has_parent_path())
        std::filesystem::create_directories(out.parent_path(), ec);
    std::string err;
    if (!saveBiomeGraphFile(exportOut_, g, &err))
        throw std::runtime_error("--export-preset: " + err);
    std::printf("export-preset: preset='%s' name='%s' nodes=%zu links=%zu out='%s'\n", exportPresetName_.c_str(),
                g.name.c_str(), g.nodes.size(), g.links.size(), exportOut_.c_str());
    return 0;
}

// Startup graph selection: --graph > --preset (explicit) > project default_biome > alpine.
BiomeGraph BiomeModule::selectStartupGraph(const core::AppContext &ctx, std::string &sourceOut) const {
    const uint64_t seed = ctx.options.seed;
    if (!graphFile_.empty()) {
        sourceOut = graphFile_;
        return loadGraph(graphFile_, seed);
    }
    if (presetExplicit_ || !ctx.project) {
        sourceOut = "preset:" + presetName_;
        if (!presetFromString(presetName_))
            throw std::runtime_error("Unknown preset '" + presetName_ + "'");
        return loadGraph(presetName_, seed);
    }
    const std::filesystem::path def = ctx.project->defaultBiomePath();
    std::error_code ec;
    if (!def.empty() && std::filesystem::is_regular_file(def, ec)) {
        sourceOut = def.string();
        return loadGraph(def.string(), seed);
    }
    if (!def.empty())
        std::fprintf(stderr, "vera-engine: project default_biome '%s' not found; falling back to alpine preset\n",
                     def.string().c_str());
    sourceOut = "preset:alpine";
    return makePreset(PresetId::AlpinePeaks, seed);
}

std::string BiomeModule::windowSubtitle() const {
    return active_ ? "Live Biome Node Graph Editor" : std::string();
}

void BiomeModule::start(core::AppContext &ctx) {
    // No biome world to edit when another module owns the scene or the editor opened empty.
    active_ = voxel_.active() && !voxel_.empty();
    if (!active_)
        return;
    if (ctx.headless)
        startHeadless(ctx);
    else
        startInteractive(ctx);
}

void BiomeModule::startHeadless(core::AppContext &ctx) {
    const core::AppOptions &o = ctx.options;
    std::string target = o.headlessTarget;
    if (target == "project") {
        if (!ctx.project)
            throw std::runtime_error("--headless-render project requires --project <dir>");
        const std::filesystem::path def = ctx.project->defaultBiomePath();
        std::error_code ec;
        if (def.empty() || !std::filesystem::is_regular_file(def, ec))
            throw std::runtime_error("--headless-render project: project default_biome not found ('" + def.string() + "')");
        target = def.string();
    } else if (ctx.project && !presetFromString(target) && !std::filesystem::exists(target)) {
        // Allow project-relative graph paths, e.g. biomes/merun_highlands.json
        const std::filesystem::path rel = ctx.project->projectDir / target;
        if (std::filesystem::exists(rel))
            target = rel.string();
    }
    // A saved mixed world can reopen with its project biome underneath the
    // live meshes. "scene" names the capture target, not a graph file.
    std::string startupSource;
    BiomeGraph g = target == "scene" ? selectStartupGraph(ctx, startupSource) : loadGraph(target, o.seed);
    auto compiled = compileBiomeGraph(g, 1);
    if (!compiled || !compiled->valid)
        throw std::runtime_error("Failed to compile biome graph: " + (compiled ? compiled->error : "null"));
    ctx.label = g.name;
    ctx.headlessMinHitFraction = 0.05; // terrain should fill a good part of the frame

    voxel_.setGenerator(compiled, compiled->asVeraGenerator());
    if (hasPaletteTint_) {
        auto pal = g.palette;
        for (auto &m : pal) {
            m.base_color[0] *= paletteTint_[0];
            m.base_color[1] *= paletteTint_[1];
            m.base_color[2] *= paletteTint_[2];
        }
        voxel_.setPalette(pal);
    } else if (g.useCustomPalette) {
        voxel_.setPalette(g.palette);
    }

    if (!o.hasCustomEye) {
        // Position camera cleanly above terrain at (0, 120) looking toward (0, -260)
        const double gh = double(std::max(compiled->evalHeightOnly(0.0f, 120.0f), compiled->defaultWaterLevel));
        ctx.headlessEye = {0.0, gh + 32.0, 120.0};
        ctx.headlessTarget = {0.0, gh + 6.0, -260.0};
    }
}

void BiomeModule::startInteractive(core::AppContext &ctx) {
    std::string startupSource;
    editor_.setGraph(selectStartupGraph(ctx, startupSource));
    if (ctx.project) {
        const core::ProjectConfig &cfg = *ctx.project;
        editor_.setProject(cfg);
        std::filesystem::path src(startupSource);
        std::error_code ec;
        if (src.extension() == ".json") {
            std::filesystem::path rel =
                std::filesystem::absolute(src, ec).lexically_normal().lexically_relative(cfg.biomesPath());
            editor_.setProjectBiomeFile(rel.empty() ? src.filename().string() : rel.string());
        } else {
            editor_.setProjectBiomeFile(fileStemForGraph(editor_.graph()));
        }
        std::printf("vera-engine: project '%s' at %s (startup graph: %s)\n", cfg.name.c_str(),
                    cfg.projectDir.string().c_str(), startupSource.c_str());
    }
    ctx.label = editor_.graph().name;

    auto compiled = editor_.compiled();
    voxel_.setGenerator(compiled, compiled->asVeraGenerator());
    pushPalette();

    // Start above the terrain, looking slightly down along -Z.
    const double ground = double(std::max(compiled->evalHeightOnly(0.0f, 110.0f), compiled->defaultWaterLevel));
    ctx.camera.position = {0.0, ground + 28.0, 110.0};
    ctx.camera.yaw = 0.0;
    ctx.camera.pitch = -0.18;
}

void BiomeModule::pushPalette() {
    const BiomeGraph &g = editor_.graph();
    if (g.useCustomPalette)
        voxel_.setPalette(g.palette);
    else
        voxel_.setPalette({});
}

void BiomeModule::pushCompiled() {
    auto next = editor_.compiled();
    if (next && next->valid)
        voxel_.setGenerator(next, next->asVeraGenerator());
}

void BiomeModule::onEvent(const SDL_Event &e, core::AppContext &ctx) {
    if (!active_ || ctx.imports.baseHidden() || e.type != SDL_EVENT_KEY_DOWN || e.key.repeat || !ctx.overlay)
        return;
    const bool typing = ctx.overlay->wantCaptureKeyboard();
    if (e.key.key == SDLK_G && !typing)
        editor_.open = !editor_.open;
    else if (e.key.key == SDLK_P && !typing)
        editor_.showPalettePanel = !editor_.showPalettePanel;
    else if (e.key.key == SDLK_F8)
        editor_.showRtPanel = !editor_.showRtPanel;
}

void BiomeModule::update(core::AppContext &ctx) {
    if (!active_ || ctx.imports.baseHidden())
        return;
    const auto now = Clock::now();
    editor::EditorTelemetry tel{};
    tel.fps = ctx.fps;
    tel.gpuMs = ctx.gpuMs;
    tel.camX = ctx.camera.position.x;
    tel.camY = ctx.camera.position.y;
    tel.camZ = ctx.camera.position.z;
    tel.camYaw = float(ctx.camera.yaw);
    tel.flyMode = ctx.flyMode;
    tel.rtEnabled = (ctx.options.rt != 0);
    tel.width = ctx.extent.width;
    tel.height = ctx.extent.height;
    const editor::EditorResult res = ctx.panelsHidden ? editor::EditorResult{} : editor_.draw(tel);

    if (res.rtQualityChanged && ctx.options.rt)
        ctx.renderer.setRTQuality(editor_.rtQuality);
    if (res.paletteChanged)
        pushPalette();

    if (res.graphChanged) {
        editor_.recompile(float(ctx.camera.position.x), float(ctx.camera.position.z));
        ctx.label = editor_.graph().name;
        pendingRebuild_ = true;
        lastEditTime_ = now;
        if (res.immediateRebuild) {
            pushCompiled();
            pendingRebuild_ = false;
        }
    } else if (pendingRebuild_ && std::chrono::duration<double, std::milli>(now - lastEditTime_).count() >= 90.0) {
        // Debounce slider drags so the world rebuilds once the edit settles.
        pushCompiled();
        pendingRebuild_ = false;
    }
}

} // namespace engine::biome

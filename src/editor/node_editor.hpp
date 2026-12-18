#pragma once
#include "graph/biome_compiler.hpp"
#include "graph/biome_graph.hpp"
#include "graph/project_config.hpp"
#include <filesystem>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace engine::editor {

struct EditorTelemetry {
    double fps = 0.0;
    double gpuMs = 0.0;
    float camX = 0.0f, camY = 0.0f, camZ = 0.0f;
    float camYaw = 0.0f;
    bool flyMode = false;
    bool rtEnabled = false;
    uint32_t width = 0, height = 0;
};

struct EditorResult {
    bool graphChanged = false;
    bool immediateRebuild = false; // true for preset/load/link changes (skip debounce)
    bool paletteChanged = false;   // instant GPU palette upload (zero brick rebuild!)
    bool rtQualityChanged = false;
    bool toggleFlyMode = false;
};

class BiomeNodeEditor {
  public:
    bool open = true;
    bool showRtPanel = false;
    bool showPalettePanel = false;
    std::array<uint32_t, 4> rtQuality{VERA_RT_MEDIUM, VERA_RT_MEDIUM, VERA_RT_MEDIUM, VERA_RT_MEDIUM};

    BiomeNodeEditor();

    void setGraph(engine::graph::BiomeGraph g);

    // Attach a loaded game project (--project <dir>): shows the project name in the
    // toolbar, adds the Project Biomes selector, and defaults Save/Load paths into
    // <project>/<biomes_dir>.
    void setProject(engine::graph::ProjectConfig cfg);
    const engine::graph::ProjectConfig *project() const noexcept { return hasProject_ ? &project_ : nullptr; }
    // Point the Save/Load path at <project>/<biomes_dir>/<fileName> (no-op without project).
    void setProjectBiomeFile(const std::string &fileName);
    engine::graph::BiomeGraph &graph() noexcept { return graph_; }
    const engine::graph::BiomeGraph &graph() const noexcept { return graph_; }
    std::shared_ptr<const engine::graph::CompiledBiomeGraph> compiled() const noexcept { return compiled_; }

    // Recompile graph & refresh 2D minimap preview immediately.
    void recompile(float camX, float camZ);

    // Draw the Biome Node Graph Editor, Inspector, Minimap, and optional RT Quality panel.
    EditorResult draw(const EditorTelemetry &t);

  private:
    engine::graph::BiomeGraph graph_;
    std::shared_ptr<const engine::graph::CompiledBiomeGraph> compiled_;
    uint64_t generation_ = 1;
    int activePreset_ = 0;

    // Canvas pan/zoom & interaction state
    float panX_ = 16.0f;
    float panY_ = 24.0f;
    float zoom_ = 0.78f;
    uint32_t selectedNodeId_ = 0;
    uint32_t draggingNodeId_ = 0;
    uint32_t linkingFromPin_ = 0;
    float contextPosX_ = 0.0f;
    float contextPosY_ = 0.0f;

    // File I/O state
    char filePathBuf_[1024] = "graphs/alpine_peaks.json";

    // Game project state (--project)
    bool hasProject_ = false;
    engine::graph::ProjectConfig project_;
    std::vector<std::filesystem::path> projectBiomes_;
    int activeProjectBiome_ = -1;
    void refreshProjectBiomes();
    void drawProjectToolbar(EditorResult &res);
    std::string statusMsg_;

    // Live 2D Heightmap + Biome minimap cache
    static constexpr int kMapRes = 72;
    std::vector<uint32_t> minimapRgba_; // packed IM_COL32
    float minimapCenterX_ = 0.0f;
    float minimapCenterZ_ = 0.0f;
    float minimapSpan_ = 420.0f;
    bool minimapDirty_ = true;

    void refreshMinimap(float cx, float cz);
    void drawCanvas(EditorResult &res);
    void drawInspector(EditorResult &res);
    void drawMinimap(const EditorTelemetry &t);
    void drawRtWindow(const EditorTelemetry &t, EditorResult &res);
    void drawPaletteWindow(EditorResult &res);
    bool drawCurveWidget(engine::graph::NodeParams &p);
    int draggingCurvePt_ = -1;
};

} // namespace engine::editor

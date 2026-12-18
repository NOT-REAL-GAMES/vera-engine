#include "editor/node_editor.hpp"
#include "graph/biome_json.hpp"
#include <imgui.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <unordered_map>

namespace engine::editor {
using namespace engine::graph;

namespace {

ImU32 pinColor(PinType t) {
    return (t == PinType::Material) ? IM_COL32(240, 178, 72, 255) : IM_COL32(92, 196, 255, 255);
}

ImU32 headerColor(NodeCategory cat, bool isOutput) {
    if (isOutput) return IM_COL32(148, 56, 56, 255);
    switch (cat) {
    case NodeCategory::Inputs: return IM_COL32(52, 98, 138, 255);
    case NodeCategory::Noise: return IM_COL32(72, 118, 78, 255);
    case NodeCategory::Math: return IM_COL32(96, 78, 132, 255);
    case NodeCategory::Biome: return IM_COL32(138, 96, 48, 255);
    }
    return IM_COL32(80, 80, 88, 255);
}

float distPointToBezier(ImVec2 p, ImVec2 p0, ImVec2 p1, ImVec2 p2, ImVec2 p3) {
    float best = 1e9f;
    constexpr int kSegs = 16;
    for (int i = 0; i <= kSegs; ++i) {
        float t = float(i) / float(kSegs);
        float u = 1.0f - t;
        float b0 = u * u * u;
        float b1 = 3.0f * u * u * t;
        float b2 = 3.0f * u * t * t;
        float b3 = t * t * t;
        float x = b0 * p0.x + b1 * p1.x + b2 * p2.x + b3 * p3.x;
        float y = b0 * p0.y + b1 * p1.y + b2 * p2.y + b3 * p3.y;
        float dx = p.x - x, dy = p.y - y;
        best = std::min(best, dx * dx + dy * dy);
    }
    return std::sqrt(best);
}

} // namespace

BiomeNodeEditor::BiomeNodeEditor() {
    graph_ = makePreset(PresetId::AlpinePeaks, 1337);
    minimapRgba_.resize(kMapRes * kMapRes, IM_COL32(30, 34, 40, 255));
    recompile(0.0f, 0.0f);
}

void BiomeNodeEditor::setGraph(BiomeGraph g) {
    graph_ = std::move(g);
    selectedNodeId_ = 0;
    draggingNodeId_ = 0;
    linkingFromPin_ = 0;
    minimapDirty_ = true;
    recompile(minimapCenterX_, minimapCenterZ_);
}

void BiomeNodeEditor::refreshProjectBiomes() {
    projectBiomes_ = hasProject_ ? listProjectBiomes(project_) : std::vector<std::filesystem::path>{};
    activeProjectBiome_ = -1;
    std::error_code ec;
    const std::filesystem::path cur = std::filesystem::weakly_canonical(std::filesystem::path(filePathBuf_), ec);
    for (size_t k = 0; k < projectBiomes_.size(); ++k) {
        std::error_code ec2;
        if (std::filesystem::weakly_canonical(projectBiomes_[k], ec2) == cur) {
            activeProjectBiome_ = int(k);
            break;
        }
    }
}

void BiomeNodeEditor::setProject(engine::graph::ProjectConfig cfg) {
    project_ = std::move(cfg);
    hasProject_ = true;
    refreshProjectBiomes();
}

void BiomeNodeEditor::setProjectBiomeFile(const std::string &fileName) {
    if (!hasProject_)
        return;
    const std::string path = project_.biomeFilePath(fileName).string();
    std::snprintf(filePathBuf_, sizeof(filePathBuf_), "%s", path.c_str());
    refreshProjectBiomes();
}

void BiomeNodeEditor::drawProjectToolbar(EditorResult &res) {
    if (!hasProject_)
        return;
    ImGui::TextColored(ImVec4(0.98f, 0.82f, 0.42f, 1.0f), "Project: %s", project_.name.c_str());
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", project_.projectDir.string().c_str());
    ImGui::SameLine();
    const std::string previewStr = (activeProjectBiome_ >= 0 && activeProjectBiome_ < int(projectBiomes_.size()))
                                       ? projectBiomes_[size_t(activeProjectBiome_)].filename().string()
                                       : std::string("(select biome)");
    ImGui::SetNextItemWidth(190.0f);
    if (ImGui::BeginCombo("Project Biomes", previewStr.c_str())) {
        if (projectBiomes_.empty())
            ImGui::TextDisabled("No .json biomes in %s", project_.biomesPath().string().c_str());
        for (size_t k = 0; k < projectBiomes_.size(); ++k) {
            const bool sel = int(k) == activeProjectBiome_;
            if (ImGui::Selectable(projectBiomes_[k].filename().string().c_str(), sel)) {
                BiomeGraph loaded;
                std::string err;
                const std::string path = projectBiomes_[k].string();
                if (loadBiomeGraphFile(path, loaded, &err)) {
                    setGraph(std::move(loaded));
                    std::snprintf(filePathBuf_, sizeof(filePathBuf_), "%s", path.c_str());
                    activeProjectBiome_ = int(k);
                    res.graphChanged = true;
                    res.immediateRebuild = true;
                    res.paletteChanged = true;
                    statusMsg_ = "Loaded project biome: " + projectBiomes_[k].filename().string();
                } else {
                    statusMsg_ = "Load error: " + err;
                }
            }
            if (sel)
                ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Refresh")) {
        refreshProjectBiomes();
        statusMsg_ = "Project biomes: " + std::to_string(projectBiomes_.size()) + " found";
    }
    ImGui::SameLine();
    ImGui::TextUnformatted("|");
    ImGui::SameLine();
}

void BiomeNodeEditor::recompile(float camX, float camZ) {
    compiled_ = compileBiomeGraph(graph_, ++generation_);
    minimapDirty_ = true;
    refreshMinimap(camX, camZ);
}

void BiomeNodeEditor::refreshMinimap(float cx, float cz) {
    if (!compiled_ || !compiled_->valid)
        return;
    minimapCenterX_ = cx;
    minimapCenterZ_ = cz;
    const float half = minimapSpan_ * 0.5f;
    const float step = minimapSpan_ / float(kMapRes);

    for (int iy = 0; iy < kMapRes; ++iy) {
        float wz = cz - half + (float(iy) + 0.5f) * step;
        for (int ix = 0; ix < kMapRes; ++ix) {
            float wx = cx - half + (float(ix) + 0.5f) * step;
            VeraVoxelColumn c = compiled_->evalColumn(wx, wz);
            float r, g, b;
            auto matSrgb = [&](uint16_t id, float &sr, float &sg, float &sb) {
                if (graph_.useCustomPalette) {
                    const auto &pm = graph_.palette[id % VERA_VOXEL_PALETTE_SIZE];
                    sr = linearToSrgb(pm.base_color[0]);
                    sg = linearToSrgb(pm.base_color[1]);
                    sb = linearToSrgb(pm.base_color[2]);
                } else {
                    const auto &m = voxelMaterialMeta(id);
                    sr = m.r; sg = m.g; sb = m.b;
                }
            };
            if (c.height < c.water_level) {
                float depth = std::clamp((c.water_level - c.height) / 14.0f, 0.0f, 1.0f);
                float wr, wg, wb;
                matSrgb(c.water_mat, wr, wg, wb);
                r = wr * (1.0f - 0.5f * depth);
                g = wg * (1.0f - 0.45f * depth);
                b = wb * (1.0f - 0.25f * depth);
            } else {
                float mr, mg, mb;
                matSrgb(c.surface_mat, mr, mg, mb);
                float elev = std::clamp((c.height + 10.0f) / 70.0f, 0.0f, 1.0f);
                float shade = std::clamp(0.72f + elev * 0.35f - std::min(c.slope, 1.5f) * 0.16f, 0.38f, 1.15f);
                r = std::clamp(mr * shade, 0.0f, 1.0f);
                g = std::clamp(mg * shade, 0.0f, 1.0f);
                b = std::clamp(mb * shade, 0.0f, 1.0f);
                // Subtle elevation contour lines every 10 m
                float mod10 = std::fmod(std::abs(c.height), 10.0f);
                if (mod10 < 0.55f) {
                    r *= 0.84f;
                    g *= 0.84f;
                    b *= 0.84f;
                }
            }
            minimapRgba_[iy * kMapRes + ix] = IM_COL32(int(r * 255.f), int(g * 255.f), int(b * 255.f), 255);
        }
    }
    minimapDirty_ = false;
}

EditorResult BiomeNodeEditor::draw(const EditorTelemetry &t) {
    EditorResult res{};

    // Refresh minimap when camera moves significantly
    if (minimapDirty_ || std::hypot(t.camX - double(minimapCenterX_), t.camZ - double(minimapCenterZ_)) > 35.0)
        refreshMinimap(float(t.camX), float(t.camZ));

    // Compact top HUD bar always visible
    ImGui::SetNextWindowPos(ImVec2(10.0f, 10.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.72f);
    ImGuiWindowFlags hudFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    if (ImGui::Begin("##HudBar", nullptr, hudFlags)) {
        ImGui::Text("Vera Engine  |  %.1f FPS (GPU %.2f ms)  |  Pos (%.0f, %.0f, %.0f)  |  %s",
                    t.fps, t.gpuMs, t.camX, t.camY, t.camZ,
                    t.flyMode ? "FLY MODE [Tab/RMB: UI]" : "EDITOR [Tab/RMB: Fly]");
        ImGui::SameLine();
        if (ImGui::SmallButton(open ? "Hide Graph [G]" : "Show Graph [G]"))
            open = !open;
        ImGui::SameLine();
        if (ImGui::SmallButton("Palette [P]"))
            showPalettePanel = !showPalettePanel;
        ImGui::SameLine();
        if (ImGui::SmallButton("RT Options [F8]"))
            showRtPanel = !showRtPanel;
    }
    ImGui::End();

    if (showPalettePanel)
        drawPaletteWindow(res);
    if (showRtPanel)
        drawRtWindow(t, res);

    if (!open)
        return res;

    // Main dock-style bottom/left editor window so top/right viewport stays visible live!
    const ImGuiIO &io = ImGui::GetIO();
    const float winW = std::min(io.DisplaySize.x - 24.0f, 1180.0f);
    const float winH = std::min(io.DisplaySize.y * 0.56f, 520.0f);
    ImGui::SetNextWindowPos(ImVec2(12.0f, io.DisplaySize.y - winH - 12.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(winW, winH), ImGuiCond_FirstUseEver);

    if (ImGui::Begin("Biome Node Graph Editor", &open)) {
        // Toolbar row
        drawProjectToolbar(res);
        const char *presets[5] = {
            presetName(PresetId::AlpinePeaks),
            presetName(PresetId::RedrockMesas),
            presetName(PresetId::Archipelago),
            presetName(PresetId::EmeraldHighlands),
            presetName(PresetId::Continents),
        };
        ImGui::SetNextItemWidth(165.0f);
        if (ImGui::Combo("Preset", &activePreset_, presets, 5)) {
            graph_ = makePreset(PresetId(activePreset_), graph_.seed);
            selectedNodeId_ = 0;
            res.graphChanged = true;
            res.immediateRebuild = true;
            res.paletteChanged = true;
            statusMsg_ = std::string("Loaded preset: ") + presets[activePreset_];
            if (hasProject_) {
                std::string stem;
                for (char c : std::string(presets[activePreset_]))
                    stem.push_back(std::isalnum(static_cast<unsigned char>(c)) ? char(std::tolower(static_cast<unsigned char>(c))) : '_');
                setProjectBiomeFile(stem + ".json");
            }
        }
        ImGui::SameLine();
        int seedInt = int(graph_.seed & 0x7fffffffu);
        ImGui::SetNextItemWidth(95.0f);
        if (ImGui::InputInt("Seed", &seedInt, 1, 100)) {
            graph_.seed = uint64_t(std::max(1, seedInt));
            res.graphChanged = true;
            res.immediateRebuild = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Add Node"))
            ImGui::OpenPopup("AddNodeToolbarPopup");
        if (ImGui::BeginPopup("AddNodeToolbarPopup")) {
            for (int c = 0; c < 4; ++c) {
                NodeCategory cat = NodeCategory(c);
                if (ImGui::BeginMenu(nodeCategoryName(cat))) {
                    for (int k = 0; k < int(NodeKind::Count); ++k) {
                        NodeKind kind = NodeKind(k);
                        if (kind == NodeKind::OutputTerrain) continue;
                        const auto &meta = nodeKindMeta(kind);
                        if (meta.category != cat) continue;
                        if (ImGui::MenuItem(meta.displayName)) {
                            uint32_t nid = graph_.addNode(kind, (200.0f - panX_) / zoom_, (140.0f - panY_) / zoom_);
                            selectedNodeId_ = nid;
                            res.graphChanged = true;
                        }
                    }
                    ImGui::EndMenu();
                }
            }
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(190.0f);
        ImGui::InputText("##FilePath", filePathBuf_, sizeof(filePathBuf_));
        ImGui::SameLine();
        if (ImGui::Button("Save")) {
            std::error_code ec;
            std::filesystem::path p(filePathBuf_);
            if (p.has_parent_path())
                std::filesystem::create_directories(p.parent_path(), ec);
            std::string err;
            if (saveBiomeGraphFile(filePathBuf_, graph_, &err))
                statusMsg_ = std::string("Saved: ") + filePathBuf_;
            else
                statusMsg_ = "Save error: " + err;
        }
        ImGui::SameLine();
        if (ImGui::Button("Load")) {
            BiomeGraph loaded;
            std::string err;
            if (loadBiomeGraphFile(filePathBuf_, loaded, &err)) {
                graph_ = std::move(loaded);
                selectedNodeId_ = 0;
                res.graphChanged = true;
                res.immediateRebuild = true;
                res.paletteChanged = true;
                statusMsg_ = std::string("Loaded: ") + filePathBuf_;
            } else {
                statusMsg_ = "Load error: " + err;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Fit")) {
            panX_ = 16.0f;
            panY_ = 24.0f;
            zoom_ = 0.62f;
        }
        if (!statusMsg_.empty()) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.65f, 0.88f, 0.65f, 1.0f), "| %s", statusMsg_.c_str());
        }

        ImGui::Separator();

        // Two-column layout: Node Canvas (left) + Inspector & Live 2D Minimap (right)
        const float sideW = 290.0f;
        const float availW = ImGui::GetContentRegionAvail().x;
        const float availH = ImGui::GetContentRegionAvail().y;

        ImGui::BeginChild("##NodeCanvasPane", ImVec2(std::max(240.0f, availW - sideW - 8.0f), availH), true,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoMove);
        drawCanvas(res);
        ImGui::EndChild();

        ImGui::SameLine();

        ImGui::BeginChild("##InspectorPane", ImVec2(sideW, availH), true);
        drawMinimap(t);
        ImGui::Separator();
        drawInspector(res);
        ImGui::EndChild();
    }
    ImGui::End();

    return res;
}

void BiomeNodeEditor::drawCanvas(EditorResult &res) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 canvasP0 = ImGui::GetCursorScreenPos();
    ImVec2 canvasSz = ImGui::GetContentRegionAvail();
    if (canvasSz.x < 50.0f) canvasSz.x = 50.0f;
    if (canvasSz.y < 50.0f) canvasSz.y = 50.0f;
    ImVec2 canvasP1(canvasP0.x + canvasSz.x, canvasP0.y + canvasSz.y);

    // Background & grid
    dl->AddRectFilled(canvasP0, canvasP1, IM_COL32(20, 23, 28, 245));
    dl->PushClipRect(canvasP0, canvasP1, true);

    const float gridStep = 40.0f * zoom_;
    for (float x = std::fmod(panX_, gridStep); x < canvasSz.x; x += gridStep)
        dl->AddLine(ImVec2(canvasP0.x + x, canvasP0.y), ImVec2(canvasP0.x + x, canvasP1.y), IM_COL32(42, 46, 54, 140));
    for (float y = std::fmod(panY_, gridStep); y < canvasSz.y; y += gridStep)
        dl->AddLine(ImVec2(canvasP0.x, canvasP0.y + y), ImVec2(canvasP1.x, canvasP0.y + y), IM_COL32(42, 46, 54, 140));

    auto toScreen = [&](float gx, float gy) -> ImVec2 {
        return ImVec2(canvasP0.x + panX_ + gx * zoom_, canvasP0.y + panY_ + gy * zoom_);
    };
    auto toGraph = [&](ImVec2 sp) -> ImVec2 {
        return ImVec2((sp.x - canvasP0.x - panX_) / zoom_, (sp.y - canvasP0.y - panY_) / zoom_);
    };

    const ImGuiIO &io = ImGui::GetIO();
    const bool canvasHovered = ImGui::IsWindowHovered();

    // Zoom with wheel
    if (canvasHovered && std::abs(io.MouseWheel) > 0.01f) {
        ImVec2 before = toGraph(io.MousePos);
        zoom_ = std::clamp(zoom_ * (io.MouseWheel > 0 ? 1.1f : 0.909f), 0.35f, 1.8f);
        ImVec2 after = toScreen(before.x, before.y);
        panX_ += io.MousePos.x - after.x;
        panY_ += io.MousePos.y - after.y;
    }

    // Pan with middle mouse or Alt+Left drag
    if (canvasHovered && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f) ||
                          (io.KeyAlt && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)))) {
        panX_ += io.MouseDelta.x;
        panY_ += io.MouseDelta.y;
    }

    // Compute pin positions & node rects
    struct NodeLayout {
        ImVec2 p0, p1;
        float headerH;
    };
    std::unordered_map<uint32_t, NodeLayout> layouts;
    std::unordered_map<uint32_t, ImVec2> pinPos;

    const float nodeW = 166.0f * zoom_;
    const float headerH = 24.0f * zoom_;
    const float rowH = 20.0f * zoom_;
    const float pinR = std::max(4.0f, 5.5f * zoom_);

    for (const auto &n : graph_.nodes) {
        size_t rows = std::max(n.inputs.size(), n.outputs.size());
        float extraH = 22.0f * zoom_;
        float h = headerH + float(std::max<size_t>(1, rows)) * rowH + extraH;
        ImVec2 p0 = toScreen(n.posX, n.posY);
        ImVec2 p1(p0.x + nodeW, p0.y + h);
        layouts[n.id] = {p0, p1, headerH};

        for (size_t i = 0; i < n.inputs.size(); ++i)
            pinPos[n.inputs[i].id] = ImVec2(p0.x, p0.y + headerH + (float(i) + 0.5f) * rowH);
        for (size_t i = 0; i < n.outputs.size(); ++i)
            pinPos[n.outputs[i].id] = ImVec2(p1.x, p0.y + headerH + (float(i) + 0.5f) * rowH);
    }

    // Draw links + detect hover for right-click disconnect
    uint32_t hoveredLinkId = 0;
    for (const auto &l : graph_.links) {
        auto itA = pinPos.find(l.fromPin);
        auto itB = pinPos.find(l.toPin);
        if (itA == pinPos.end() || itB == pinPos.end()) continue;
        ImVec2 a = itA->second, b = itB->second;
        float dx = std::max(36.0f * zoom_, std::abs(b.x - a.x) * 0.48f);
        ImVec2 c1(a.x + dx, a.y), c2(b.x - dx, b.y);
        const Pin *sp = graph_.findPin(l.fromPin);
        bool near = canvasHovered && distPointToBezier(io.MousePos, a, c1, c2, b) < 7.0f;
        if (near) hoveredLinkId = l.id;
        ImU32 col = near ? IM_COL32(255, 110, 110, 255) : pinColor(sp ? sp->type : PinType::Float);
        dl->AddBezierCubic(a, c1, c2, b, col, near ? 3.5f : 2.3f);
    }

    // Draw live dragging wire
    if (linkingFromPin_ != 0 && pinPos.count(linkingFromPin_)) {
        ImVec2 a = pinPos[linkingFromPin_];
        ImVec2 b = io.MousePos;
        const Pin *sp = graph_.findPin(linkingFromPin_);
        bool fromOut = sp && sp->isOutput;
        float dir = fromOut ? 1.0f : -1.0f;
        float dx = std::max(40.0f, std::abs(b.x - a.x) * 0.45f);
        dl->AddBezierCubic(a, ImVec2(a.x + dir * dx, a.y), ImVec2(b.x - dir * dx, b.y), b,
                           pinColor(sp ? sp->type : PinType::Float), 2.5f);
    }

    // Draw nodes & handle pin/node clicks
    uint32_t hoveredPin = 0;
    uint32_t hoveredNode = 0;
    for (const auto &n : graph_.nodes) {
        const auto &L = layouts[n.id];
        bool sel = (n.id == selectedNodeId_);
        const auto &meta = nodeKindMeta(n.kind);

        dl->AddRectFilled(L.p0, L.p1, IM_COL32(34, 38, 46, 240), 6.0f);
        dl->AddRectFilled(L.p0, ImVec2(L.p1.x, L.p0.y + L.headerH),
                          headerColor(meta.category, n.kind == NodeKind::OutputTerrain), 6.0f, ImDrawFlags_RoundCornersTop);
        dl->AddRect(L.p0, L.p1, sel ? IM_COL32(255, 208, 86, 255) : IM_COL32(72, 78, 92, 220), 6.0f, 0,
                    sel ? 2.2f : 1.0f);

        // Node title
        if (zoom_ >= 0.45f) {
            dl->AddText(ImVec2(L.p0.x + 8.0f * zoom_, L.p0.y + 4.0f * zoom_),
                        IM_COL32(242, 245, 250, 255), n.label.c_str());
        }

        // Compact inline value summary
        char summary[64] = "";
        if (n.kind == NodeKind::Constant)
            std::snprintf(summary, sizeof(summary), "= %.2f", n.params.value);
        else if (n.kind == NodeKind::MaterialId)
            std::snprintf(summary, sizeof(summary), "%s", voxelMaterialMeta(n.params.materialId).name);
        else if (n.kind == NodeKind::FBM2D || n.kind == NodeKind::RidgedNoise2D)
            std::snprintf(summary, sizeof(summary), "sc %.4f | oct %d", n.params.scale, n.params.octaves);
        else if (n.kind == NodeKind::DomainWarp2D)
            std::snprintf(summary, sizeof(summary), "amp %.0fm", n.params.warpAmp);
        else if (n.kind == NodeKind::Remap)
            std::snprintf(summary, sizeof(summary), "[%.0f .. %.0f]", n.params.outMin, n.params.outMax);
        else if (n.kind == NodeKind::Terrace)
            std::snprintf(summary, sizeof(summary), "%d steps", n.params.steps);
        else if (n.kind == NodeKind::HeightMask)
            std::snprintf(summary, sizeof(summary), "%.0f..%.0fm", n.params.minVal, n.params.maxVal);
        else if (n.kind == NodeKind::RiverCarve)
            std::snprintf(summary, sizeof(summary), "w %.3f | d %.0fm", n.params.riverWidth, n.params.riverDepth);
        else if (n.kind == NodeKind::ErosionDetail)
            std::snprintf(summary, sizeof(summary), "str %.1f | oct %d", n.params.strength, n.params.octaves);
        else if (n.kind == NodeKind::BiomeBlend4)
            std::snprintf(summary, sizeof(summary), "sharp %.1f", n.params.sharpness);
        else if (n.kind == NodeKind::ClimateMap)
            std::snprintf(summary, sizeof(summary), "warp %.0fm", n.params.warpAmp);

        if (n.kind == NodeKind::Curve && zoom_ >= 0.50f) {
            ImVec2 cp0(L.p0.x + 12.0f * zoom_, L.p1.y - 34.0f * zoom_);
            ImVec2 cp1(L.p1.x - 12.0f * zoom_, L.p1.y - 6.0f * zoom_);
            dl->AddRectFilled(cp0, cp1, IM_COL32(18, 22, 30, 220), 3.0f);
            dl->AddRect(cp0, cp1, IM_COL32(72, 84, 108, 180), 3.0f);
            float vMin = n.params.curveV[0], vMax = n.params.curveV[0];
            int cnt = std::clamp(n.params.curveCount, 2, NodeParams::kMaxCurvePoints);
            for (int ci = 1; ci < cnt; ++ci) {
                vMin = std::min(vMin, n.params.curveV[ci]);
                vMax = std::max(vMax, n.params.curveV[ci]);
            }
            if (vMax - vMin < 0.25f) { vMin -= 0.15f; vMax += 0.15f; }
            ImVec2 prev{};
            for (int si = 0; si <= 20; ++si) {
                float u = float(si) / 20.0f;
                float xEval = n.params.minVal + (n.params.maxVal - n.params.minVal) * u;
                float yVal = evalMonotonicCurve(n.params, xEval);
                float yn = std::clamp((yVal - vMin) / (vMax - vMin), 0.0f, 1.0f);
                ImVec2 pt(cp0.x + u * (cp1.x - cp0.x), cp1.y - yn * (cp1.y - cp0.y));
                if (si > 0)
                    dl->AddLine(prev, pt, IM_COL32(110, 210, 255, 240), 1.8f);
                prev = pt;
            }
        }

        if (summary[0] && zoom_ >= 0.50f) {
            float sy = L.p1.y - 18.0f * zoom_;
            if (n.kind == NodeKind::MaterialId) {
                const auto &mm = voxelMaterialMeta(n.params.materialId);
                dl->AddRectFilled(ImVec2(L.p0.x + 8.0f * zoom_, sy + 2.0f),
                                  ImVec2(L.p0.x + 20.0f * zoom_, sy + 14.0f * zoom_),
                                  IM_COL32(int(mm.r * 255), int(mm.g * 255), int(mm.b * 255), 255), 2.0f);
                dl->AddText(ImVec2(L.p0.x + 24.0f * zoom_, sy), IM_COL32(205, 212, 224, 255), summary);
            } else {
                dl->AddText(ImVec2(L.p0.x + 8.0f * zoom_, sy), IM_COL32(180, 192, 210, 255), summary);
            }
        }

        // Pins
        for (const auto &p : n.inputs) {
            ImVec2 cp = pinPos[p.id];
            bool pHov = std::hypot(io.MousePos.x - cp.x, io.MousePos.y - cp.y) <= pinR + 4.0f;
            if (pHov) hoveredPin = p.id;
            dl->AddCircleFilled(cp, pHov ? pinR * 1.25f : pinR, pinColor(p.type));
            if (zoom_ >= 0.52f)
                dl->AddText(ImVec2(cp.x + pinR + 4.0f, cp.y - 7.0f), IM_COL32(210, 216, 226, 255), p.name.c_str());
        }
        for (const auto &p : n.outputs) {
            ImVec2 cp = pinPos[p.id];
            bool pHov = std::hypot(io.MousePos.x - cp.x, io.MousePos.y - cp.y) <= pinR + 4.0f;
            if (pHov) hoveredPin = p.id;
            dl->AddCircleFilled(cp, pHov ? pinR * 1.25f : pinR, pinColor(p.type));
            if (zoom_ >= 0.52f) {
                ImVec2 ts = ImGui::CalcTextSize(p.name.c_str());
                dl->AddText(ImVec2(cp.x - pinR - 4.0f - ts.x, cp.y - 7.0f), IM_COL32(210, 216, 226, 255), p.name.c_str());
            }
        }

        if (canvasHovered && io.MousePos.x >= L.p0.x && io.MousePos.x <= L.p1.x &&
            io.MousePos.y >= L.p0.y && io.MousePos.y <= L.p1.y) {
            hoveredNode = n.id;
        }
    }

    // Mouse interactions
    if (canvasHovered && !io.KeyAlt) {
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (hoveredPin != 0) {
                linkingFromPin_ = hoveredPin;
            } else if (hoveredNode != 0) {
                selectedNodeId_ = hoveredNode;
                draggingNodeId_ = hoveredNode;
            } else {
                selectedNodeId_ = 0;
            }
        }
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            if (hoveredLinkId != 0) {
                graph_.removeLink(hoveredLinkId);
                res.graphChanged = true;
                res.immediateRebuild = true;
                statusMsg_ = "Disconnected link";
            } else if (hoveredPin != 0) {
                if (graph_.removeLinksForPin(hoveredPin)) {
                    res.graphChanged = true;
                    res.immediateRebuild = true;
                    statusMsg_ = "Cleared pin links";
                }
            } else if (hoveredNode == 0) {
                ImVec2 gp = toGraph(io.MousePos);
                contextPosX_ = gp.x;
                contextPosY_ = gp.y;
                ImGui::OpenPopup("CanvasAddNodePopup");
            }
        }
    }

    if (draggingNodeId_ != 0) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (Node *dn = graph_.findNode(draggingNodeId_)) {
                dn->posX += io.MouseDelta.x / zoom_;
                dn->posY += io.MouseDelta.y / zoom_;
            }
        } else {
            draggingNodeId_ = 0;
        }
    }

    if (linkingFromPin_ != 0 && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        if (hoveredPin != 0 && hoveredPin != linkingFromPin_) {
            uint32_t lid = graph_.addLink(linkingFromPin_, hoveredPin);
            if (lid != 0) {
                res.graphChanged = true;
                res.immediateRebuild = true;
                statusMsg_ = "Connected link";
            } else {
                statusMsg_ = "Link rejected (type mismatch or cycle)";
            }
        }
        linkingFromPin_ = 0;
    }

    // Delete key removes selected node
    if (canvasHovered && selectedNodeId_ != 0 && ImGui::IsKeyPressed(ImGuiKey_Delete)) {
        if (graph_.removeNode(selectedNodeId_)) {
            selectedNodeId_ = 0;
            res.graphChanged = true;
            res.immediateRebuild = true;
            statusMsg_ = "Deleted node";
        }
    }

    dl->PopClipRect();

    // Right-click canvas context menu
    if (ImGui::BeginPopup("CanvasAddNodePopup")) {
        ImGui::TextDisabled("Add Biome Node");
        ImGui::Separator();
        for (int c = 0; c < 4; ++c) {
            NodeCategory cat = NodeCategory(c);
            if (ImGui::BeginMenu(nodeCategoryName(cat))) {
                for (int k = 0; k < int(NodeKind::Count); ++k) {
                    NodeKind kind = NodeKind(k);
                    if (kind == NodeKind::OutputTerrain) continue;
                    const auto &meta = nodeKindMeta(kind);
                    if (meta.category != cat) continue;
                    if (ImGui::MenuItem(meta.displayName)) {
                        uint32_t nid = graph_.addNode(kind, contextPosX_, contextPosY_);
                        selectedNodeId_ = nid;
                        res.graphChanged = true;
                    }
                }
                ImGui::EndMenu();
            }
        }
        ImGui::EndPopup();
    }
}

void BiomeNodeEditor::drawMinimap(const EditorTelemetry &t) {
    ImGui::Text("2D Height & Biome Map (%.0fm)", minimapSpan_);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float mapPx = std::min(ImGui::GetContentRegionAvail().x, 196.0f);
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImVec2 p1(p0.x + mapPx, p0.y + mapPx);
    ImGui::Dummy(ImVec2(mapPx, mapPx));

    const float cell = mapPx / float(kMapRes);
    for (int iy = 0; iy < kMapRes; ++iy) {
        float y0 = p0.y + float(iy) * cell;
        float y1 = y0 + cell + 0.5f;
        for (int ix = 0; ix < kMapRes; ++ix) {
            float x0 = p0.x + float(ix) * cell;
            dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + cell + 0.5f, y1), minimapRgba_[iy * kMapRes + ix]);
        }
    }
    dl->AddRect(p0, p1, IM_COL32(110, 118, 134, 255));

    // Camera position & heading marker
    float u = float((t.camX - (double(minimapCenterX_) - double(minimapSpan_) * 0.5)) / double(minimapSpan_));
    float v = float((t.camZ - (double(minimapCenterZ_) - double(minimapSpan_) * 0.5)) / double(minimapSpan_));
    if (u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f) {
        ImVec2 c(p0.x + u * mapPx, p0.y + v * mapPx);
        ImVec2 tip(c.x + std::sin(t.camYaw) * 9.0f, c.y - std::cos(t.camYaw) * 9.0f);
        dl->AddLine(c, tip, IM_COL32(255, 240, 90, 255), 2.0f);
        dl->AddCircleFilled(c, 3.5f, IM_COL32(255, 72, 72, 255));
    }
}

void BiomeNodeEditor::drawInspector(EditorResult &res) {
    ImGui::TextUnformatted("Node Inspector");
    Node *n = graph_.findNode(selectedNodeId_);
    if (!n) {
        ImGui::TextDisabled("Select a node to edit its parameters.\nRight-click canvas to add nodes.\nRight-click a link to disconnect.");
        return;
    }

    ImGui::TextColored(ImVec4(0.95f, 0.82f, 0.38f, 1.0f), "%s (#%u)", n->label.c_str(), n->id);
    ImGui::TextDisabled("Type: %s", nodeKindMeta(n->kind).displayName);
    ImGui::Separator();

    bool ch = false;
    auto &p = n->params;
    switch (n->kind) {
    case NodeKind::Constant:
        ch |= ImGui::DragFloat("Value", &p.value, 0.1f, -128.0f, 128.0f);
        break;
    case NodeKind::MaterialId: {
        const auto &mats = voxelMaterials();
        const char *curName = voxelMaterialMeta(p.materialId).name;
        if (ImGui::BeginCombo("Material", curName)) {
            for (const auto &m : mats) {
                bool sel = (m.id == p.materialId);
                ImGui::PushID(m.id);
                if (ImGui::Selectable(m.name, sel)) {
                    p.materialId = m.id;
                    ch = true;
                    res.immediateRebuild = true;
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        break;
    }
    case NodeKind::FBM2D:
    case NodeKind::RidgedNoise2D:
        ch |= ImGui::DragFloat("Scale", &p.scale, 0.0002f, 0.0005f, 0.1f, "%.4f");
        ch |= ImGui::SliderInt("Octaves", &p.octaves, 1, 8);
        ch |= ImGui::DragFloat("Lacunarity", &p.lacunarity, 0.02f, 1.2f, 3.5f);
        ch |= ImGui::DragFloat("Gain", &p.gain, 0.01f, 0.15f, 0.85f);
        ch |= ImGui::InputInt("Seed Offset", &p.seedOffset);
        break;
    case NodeKind::ValueNoise2D:
    case NodeKind::Perlin2D:
    case NodeKind::Voronoi2D:
        ch |= ImGui::DragFloat("Scale", &p.scale, 0.0003f, 0.0005f, 0.1f, "%.4f");
        ch |= ImGui::InputInt("Seed Offset", &p.seedOffset);
        break;
    case NodeKind::DomainWarp2D:
        ch |= ImGui::DragFloat("Scale", &p.scale, 0.0002f, 0.0005f, 0.05f, "%.4f");
        ch |= ImGui::DragFloat("Amplitude (m)", &p.warpAmp, 0.5f, 0.0f, 120.0f);
        ch |= ImGui::SliderInt("Octaves", &p.octaves, 1, 5);
        ch |= ImGui::InputInt("Seed Offset", &p.seedOffset);
        break;
    case NodeKind::CaveNoise3D:
        ch |= ImGui::DragFloat("Scale", &p.scale, 0.001f, 0.01f, 0.15f, "%.4f");
        ch |= ImGui::SliderFloat("Threshold", &p.minVal, 0.45f, 0.85f);
        ch |= ImGui::SliderInt("Octaves", &p.octaves, 1, 2);
        ch |= ImGui::InputInt("Seed Offset", &p.seedOffset);
        break;
    case NodeKind::Clamp:
    case NodeKind::Smoothstep:
    case NodeKind::SlopeMask:
        ch |= ImGui::DragFloat("Min", &p.minVal, 0.02f, -100.0f, 200.0f);
        ch |= ImGui::DragFloat("Max", &p.maxVal, 0.02f, -100.0f, 200.0f);
        break;
    case NodeKind::Power:
        ch |= ImGui::DragFloat("Exponent", &p.value, 0.05f, 0.1f, 8.0f);
        break;
    case NodeKind::Remap:
        ch |= ImGui::DragFloat("In Min", &p.minVal, 0.02f, -100.0f, 100.0f);
        ch |= ImGui::DragFloat("In Max", &p.maxVal, 0.02f, -100.0f, 100.0f);
        ch |= ImGui::DragFloat("Out Min", &p.outMin, 0.5f, -120.0f, 180.0f);
        ch |= ImGui::DragFloat("Out Max", &p.outMax, 0.5f, -120.0f, 180.0f);
        break;
    case NodeKind::Terrace:
        ch |= ImGui::SliderInt("Steps", &p.steps, 2, 16);
        ch |= ImGui::DragFloat("Min Elev", &p.minVal, 0.5f, -60.0f, 120.0f);
        ch |= ImGui::DragFloat("Max Elev", &p.maxVal, 0.5f, -60.0f, 180.0f);
        ch |= ImGui::SliderFloat("Smoothness", &p.smoothness, 0.02f, 0.5f);
        break;
    case NodeKind::HeightMask:
        ch |= ImGui::DragFloat("Min Height", &p.minVal, 0.5f, -60.0f, 180.0f);
        ch |= ImGui::DragFloat("Max Height", &p.maxVal, 0.5f, -60.0f, 220.0f);
        ch |= ImGui::DragFloat("Falloff", &p.smoothness, 0.2f, 0.1f, 30.0f);
        break;
    case NodeKind::MaterialBlend:
        ch |= ImGui::SliderFloat("Threshold", &p.value, 0.0f, 1.0f);
        break;
    case NodeKind::ClimateMap:
        ch |= ImGui::DragFloat("Temp Scale", &p.tempScale, 0.0001f, 0.0002f, 0.02f, "%.4f");
        ch |= ImGui::DragFloat("Moist Scale", &p.moistScale, 0.0001f, 0.0002f, 0.02f, "%.4f");
        ch |= ImGui::DragFloat("Cont Scale", &p.contScale, 0.0001f, 0.0002f, 0.02f, "%.4f");
        ch |= ImGui::DragFloat("Warp Strength", &p.warpAmp, 2.0f, 0.0f, 250.0f, "%.1f m");
        ch |= ImGui::InputInt("Seed Offset", &p.seedOffset);
        break;
    case NodeKind::BiomeBlend4: {
        ch |= ImGui::SliderFloat("Sharpness", &p.sharpness, 0.5f, 30.0f);
        static const char *kBNames[4] = {"Biome 0", "Biome 1", "Biome 2", "Biome 3"};
        for (int i = 0; i < 4; ++i) {
            ImGui::PushID(i);
            ImGui::Text("%s Climate:", kBNames[i]);
            ch |= ImGui::SliderFloat("Temp", &p.biomeTemp[i], 0.0f, 1.0f);
            ch |= ImGui::SliderFloat("Moist", &p.biomeMoist[i], 0.0f, 1.0f);
            ImGui::PopID();
        }
        break;
    }
    case NodeKind::RiverCarve:
        ch |= ImGui::DragFloat("Scale", &p.scale, 0.0002f, 0.0003f, 0.03f, "%.4f");
        ch |= ImGui::DragFloat("Warp Amp", &p.warpAmp, 2.0f, 0.0f, 200.0f, "%.1f m");
        ch |= ImGui::SliderFloat("River Width", &p.riverWidth, 0.01f, 0.25f);
        ch |= ImGui::DragFloat("River Depth", &p.riverDepth, 0.5f, 1.0f, 45.0f, "%.1f m");
        ch |= ImGui::SliderFloat("Bank Smooth", &p.smoothness, 0.05f, 1.0f);
        ch |= ImGui::InputInt("Seed Offset", &p.seedOffset);
        break;
    case NodeKind::ErosionDetail:
        ch |= ImGui::DragFloat("Scale", &p.scale, 0.0005f, 0.001f, 0.08f, "%.4f");
        ch |= ImGui::DragFloat("Strength", &p.strength, 0.25f, 0.0f, 40.0f, "%.1f m");
        ch |= ImGui::SliderFloat("Ridge Sharp", &p.ridgeSharpness, 0.0f, 4.0f);
        ch |= ImGui::SliderFloat("Talus Bias", &p.talusBias, 0.0f, 1.0f);
        ch |= ImGui::SliderInt("Octaves", &p.octaves, 1, 8);
        ch |= ImGui::InputInt("Seed Offset", &p.seedOffset);
        break;
    case NodeKind::Curve:
        ch |= drawCurveWidget(p);
        break;
    default:
        ImGui::TextDisabled("No editable parameters on this node.");
        break;
    }

    if (n->kind != NodeKind::OutputTerrain) {
        ImGui::Spacing();
        if (ImGui::Button("Delete Node")) {
            graph_.removeNode(n->id);
            selectedNodeId_ = 0;
            ch = true;
            res.immediateRebuild = true;
        }
    }

    if (ch)
        res.graphChanged = true;
}

void BiomeNodeEditor::drawRtWindow(const EditorTelemetry &t, EditorResult &res) {
    ImGui::SetNextWindowPos(ImVec2(14.0f, 52.0f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Vera RT Quality (F8)", &showRtPanel, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (!t.rtEnabled) {
            ImGui::TextDisabled("Ray tracing disabled (launch with --rt 1 or --sparse-rt).");
        } else {
            static constexpr const char *kLabels[4] = {"RT Shadows", "RT Reflections", "RT AO", "RT GI"};
            static constexpr const char *kTiers[4] = {"Off", "Low", "Med", "High"};
            for (int i = 0; i < 4; ++i) {
                int q = int(rtQuality[i]);
                if (ImGui::Combo(kLabels[i], &q, kTiers, 4)) {
                    rtQuality[i] = uint32_t(q);
                    res.rtQualityChanged = true;
                }
            }
        }
    }
    ImGui::End();
}

bool BiomeNodeEditor::drawCurveWidget(NodeParams &p) {
    bool ch = false;
    ch |= ImGui::DragFloat("In Min", &p.minVal, 0.05f, -100.0f, 100.0f);
    ch |= ImGui::DragFloat("In Max", &p.maxVal, 0.05f, -100.0f, 100.0f);

    if (ImGui::SmallButton("S-Curve")) {
        p.curveCount = 4;
        p.curveT = {0.0f, 0.33f, 0.66f, 1.0f, 1.0f, 1.0f};
        p.curveV = {0.0f, 0.15f, 0.85f, 1.0f, 1.0f, 1.0f};
        ch = true;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Shelf")) {
        p.curveCount = 5;
        p.curveT = {0.0f, 0.28f, 0.48f, 0.72f, 1.0f, 1.0f};
        p.curveV = {0.10f, 0.22f, 0.68f, 1.05f, 1.35f, 1.35f};
        ch = true;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Alpine")) {
        p.curveCount = 4;
        p.curveT = {0.0f, 0.40f, 0.75f, 1.0f, 1.0f, 1.0f};
        p.curveV = {0.0f, 0.12f, 0.55f, 1.25f, 1.25f, 1.25f};
        ch = true;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Terrace")) {
        p.curveCount = 6;
        p.curveT = {0.0f, 0.22f, 0.32f, 0.62f, 0.72f, 1.0f};
        p.curveV = {0.0f, 0.08f, 0.48f, 0.52f, 0.92f, 1.0f};
        ch = true;
    }

    int cnt = std::clamp(p.curveCount, 2, NodeParams::kMaxCurvePoints);
    if (ImGui::SmallButton("+ Point") && cnt < NodeParams::kMaxCurvePoints) {
        p.curveT[cnt] = 0.5f;
        p.curveV[cnt] = evalMonotonicCurve(p, p.minVal + 0.5f * (p.maxVal - p.minVal));
        p.curveCount = cnt + 1;
        ch = true;
        cnt = p.curveCount;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("- Point") && cnt > 2) {
        p.curveCount = cnt - 1;
        ch = true;
        cnt = p.curveCount;
    }

    float vMin = 0.0f, vMax = 1.0f;
    for (int i = 0; i < cnt; ++i) {
        vMin = std::min(vMin, p.curveV[i]);
        vMax = std::max(vMax, p.curveV[i]);
    }
    float pad = std::max(0.15f, (vMax - vMin) * 0.15f);
    vMin -= pad;
    vMax += pad;

    const ImVec2 canvasSize(220.0f, 130.0f);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + canvasSize.x, p0.y + canvasSize.y);
    ImGui::InvisibleButton("##CurveCanvas", canvasSize);
    const bool hovered = ImGui::IsItemHovered();
    const ImGuiIO &io = ImGui::GetIO();
    ImDrawList *dl = ImGui::GetWindowDrawList();

    dl->AddRectFilled(p0, p1, IM_COL32(20, 24, 32, 245), 4.0f);
    dl->AddRect(p0, p1, IM_COL32(82, 96, 122, 220), 4.0f);
    for (int g = 1; g < 4; ++g) {
        float gx = p0.x + canvasSize.x * (float(g) / 4.0f);
        float gy = p0.y + canvasSize.y * (float(g) / 4.0f);
        dl->AddLine(ImVec2(gx, p0.y), ImVec2(gx, p1.y), IM_COL32(48, 56, 72, 140));
        dl->AddLine(ImVec2(p0.x, gy), ImVec2(p1.x, gy), IM_COL32(48, 56, 72, 140));
    }

    auto toScreen = [&](float t, float v) {
        float sx = p0.x + std::clamp(t, 0.0f, 1.0f) * canvasSize.x;
        float sy = p1.y - std::clamp((v - vMin) / (vMax - vMin), 0.0f, 1.0f) * canvasSize.y;
        return ImVec2(sx, sy);
    };

    ImVec2 prev{};
    for (int s = 0; s <= 48; ++s) {
        float u = float(s) / 48.0f;
        float xEval = p.minVal + (p.maxVal - p.minVal) * u;
        float yVal = evalMonotonicCurve(p, xEval);
        ImVec2 sp = toScreen(u, yVal);
        if (s > 0)
            dl->AddLine(prev, sp, IM_COL32(95, 205, 255, 255), 2.2f);
        prev = sp;
    }

    if (!ImGui::IsMouseDown(0))
        draggingCurvePt_ = -1;

    for (int i = 0; i < cnt; ++i) {
        ImVec2 sp = toScreen(p.curveT[i], p.curveV[i]);
        bool ptHov = hovered && std::hypot(io.MousePos.x - sp.x, io.MousePos.y - sp.y) <= 9.0f;
        if (ptHov && ImGui::IsMouseClicked(0))
            draggingCurvePt_ = i;
        if (draggingCurvePt_ == i && ImGui::IsMouseDown(0)) {
            float nt = std::clamp((io.MousePos.x - p0.x) / canvasSize.x, 0.0f, 1.0f);
            float nv = vMin + std::clamp((p1.y - io.MousePos.y) / canvasSize.y, 0.0f, 1.0f) * (vMax - vMin);
            if (i == 0) nt = 0.0f;
            if (i == cnt - 1) nt = 1.0f;
            p.curveT[i] = nt;
            p.curveV[i] = nv;
            ch = true;
        }
        ImU32 col = (draggingCurvePt_ == i || ptHov) ? IM_COL32(255, 220, 90, 255) : IM_COL32(240, 245, 255, 240);
        dl->AddCircleFilled(sp, (draggingCurvePt_ == i || ptHov) ? 6.0f : 4.8f, col);
        dl->AddCircle(sp, 6.2f, IM_COL32(18, 22, 30, 255), 0, 1.5f);
        if (ptHov || draggingCurvePt_ == i)
            ImGui::SetTooltip("Pt %d: t=%.2f, v=%.2f", i, p.curveT[i], p.curveV[i]);
    }

    for (int i = 0; i < cnt; ++i) {
        ImGui::PushID(i);
        float pair[2] = {p.curveT[i], p.curveV[i]};
        char lbl[24];
        std::snprintf(lbl, sizeof(lbl), "Pt %d (t,v)", i);
        if (ImGui::DragFloat2(lbl, pair, 0.01f, -2.0f, 4.0f, "%.2f")) {
            p.curveT[i] = std::clamp(pair[0], 0.0f, 1.0f);
            p.curveV[i] = pair[1];
            ch = true;
        }
        ImGui::PopID();
    }
    return ch;
}

void BiomeNodeEditor::drawPaletteWindow(EditorResult &res) {
    ImGui::SetNextWindowPos(ImVec2(14.0f, 52.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(430.0f, 520.0f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Voxel Material Palette Editor (P)", &showPalettePanel)) {
        ImGui::TextWrapped("Live GPU palette: edits update the 32.5 km world on the very next frame with zero brick rebuild.");
        if (ImGui::Button("Reset Defaults")) {
            graph_.resetPalette();
            res.paletteChanged = true;
            minimapDirty_ = true;
            statusMsg_ = "Palette reset to Vera defaults";
        }
        ImGui::SameLine();
        ImGui::TextDisabled(graph_.useCustomPalette ? "[Custom Palette Active]" : "[Vera Default Palette]");
        ImGui::Separator();

        ImGui::BeginChild("PaletteScroll", ImVec2(0, 0), false);
        const auto &metas = voxelMaterials();
        for (uint32_t i = 0; i < VERA_VOXEL_PALETTE_SIZE; ++i) {
            auto &m = graph_.palette[i];
            ImGui::PushID(int(i));
            float srgb[3] = {
                linearToSrgb(m.base_color[0]),
                linearToSrgb(m.base_color[1]),
                linearToSrgb(m.base_color[2]),
            };
            char hdr[64];
            std::snprintf(hdr, sizeof(hdr), "%02u: %s", i, metas[i].name);
            bool edited = false;
            ImGui::SetNextItemWidth(165.0f);
            if (ImGui::ColorEdit3(hdr, srgb, ImGuiColorEditFlags_NoInputs)) {
                m.base_color[0] = srgbToLinear(srgb[0]);
                m.base_color[1] = srgbToLinear(srgb[1]);
                m.base_color[2] = srgbToLinear(srgb[2]);
                edited = true;
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(76.0f);
            edited |= ImGui::SliderFloat("R", &m.roughness, 0.02f, 1.0f, "%.2f");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(72.0f);
            edited |= ImGui::SliderFloat("M", &m.metallic, 0.0f, 1.0f, "%.2f");

            float emMax = std::max({m.emissive[0], m.emissive[1], m.emissive[2]});
            float emCol[3] = {
                emMax > 1e-4f ? linearToSrgb(m.emissive[0] / emMax) : 1.0f,
                emMax > 1e-4f ? linearToSrgb(m.emissive[1] / emMax) : 1.0f,
                emMax > 1e-4f ? linearToSrgb(m.emissive[2] / emMax) : 1.0f,
            };
            float emInt = emMax;
            ImGui::SameLine();
            if (ImGui::ColorEdit3("##EmCol", emCol, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel)) {
                if (emInt < 0.1f) emInt = 1.0f;
                m.emissive[0] = srgbToLinear(emCol[0]) * emInt;
                m.emissive[1] = srgbToLinear(emCol[1]) * emInt;
                m.emissive[2] = srgbToLinear(emCol[2]) * emInt;
                edited = true;
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(54.0f);
            if (ImGui::DragFloat("##EmInt", &emInt, 0.1f, 0.0f, 12.0f, "E%.1f")) {
                m.emissive[0] = srgbToLinear(emCol[0]) * emInt;
                m.emissive[1] = srgbToLinear(emCol[1]) * emInt;
                m.emissive[2] = srgbToLinear(emCol[2]) * emInt;
                edited = true;
            }

            if (edited) {
                graph_.useCustomPalette = true;
                res.paletteChanged = true;
                minimapDirty_ = true;
            }
            ImGui::PopID();
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

} // namespace engine::editor

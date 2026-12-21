// Editor UI for game objects: hierarchy tree, inspector and viewport gizmos.
#include "modules/objects/objects_module.hpp"
#include "core/fly_camera.hpp"
#include "core/asset_controls.hpp"

#include <imgui.h>
#include <ImGuizmo.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <cstdint>
#include <cstdio>

namespace engine::objects {
namespace {

constexpr const char *kDragPayload = "ENGINE_OBJECT";

// Camera-relative view and projection matching what Vera renders, in the
// OpenGL-style clip space ImGuizmo and the marker projection expect.
struct ViewProjection {
    glm::mat4 view;
    glm::mat4 proj;
};

ViewProjection viewProjection(const core::FlyCamera &cam, float aspect) {
    ViewProjection vp;
    vp.view = glm::lookAtRH(glm::vec3(0.0f), glm::vec3(cam.forward()), glm::vec3(cam.up()));
    vp.proj = glm::perspectiveRH_NO(glm::radians(float(core::kVerticalFovDegrees)), aspect,
                                    float(core::kNearPlane), 1000.0f);
    return vp;
}

} // namespace

void ObjectsModule::drawHierarchyNode(Entity e) {
    const std::vector<Entity> &children = world_.childrenOf(e);
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick |
                               ImGuiTreeNodeFlags_SpanAvailWidth;
    if (children.empty())
        flags |= ImGuiTreeNodeFlags_Leaf;
    if (e == selected_)
        flags |= ImGuiTreeNodeFlags_Selected;

    const std::string &name = world_.registry.get<Name>(e).value;
    const char *tag = world_.registry.all_of<PointLight>(e) ? "  [light]"
                      : world_.registry.all_of<MeshModel>(e) ? "  [mesh]"
                      : world_.registry.all_of<ActorBinding>(e) ? "  [part]" : "";
    const bool open = ImGui::TreeNodeEx(reinterpret_cast<void *>(uintptr_t(entt::to_integral(e))), flags, "%s%s",
                                        name.empty() ? "(unnamed)" : name.c_str(), tag);
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
        selected_ = e;

    if (ImGui::BeginDragDropSource()) {
        ImGui::SetDragDropPayload(kDragPayload, &e, sizeof(Entity));
        ImGui::Text("Move %s", name.c_str());
        ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(kDragPayload))
            pending_ = {Pending::Reparent, *static_cast<const Entity *>(payload->Data), e};
        ImGui::EndDragDropTarget();
    }
    if (ImGui::BeginPopupContextItem()) {
        selected_ = e;
        if (ImGui::MenuItem("Add child object")) pending_ = {Pending::AddEmpty, e, kNoEntity};
        if (ImGui::MenuItem("Add child point light")) pending_ = {Pending::AddLight, e, kNoEntity};
        if (ImGui::MenuItem("Add mesh...", nullptr, false, !world_.registry.all_of<MeshModel>(e))) {
            meshTarget_ = e;
            openMeshPopup_ = true;
        }
        if (ImGui::MenuItem("Move to top level", nullptr, false, world_.valid(world_.parentOf(e))))
            pending_ = {Pending::Reparent, e, kNoEntity};
        ImGui::Separator();
        if (ImGui::MenuItem("Delete")) pending_ = {Pending::Delete, e, kNoEntity};
        ImGui::EndPopup();
    }

    if (open) {
        for (Entity c : children)
            drawHierarchyNode(c);
        ImGui::TreePop();
    }
}

void ObjectsModule::drawInspector(core::AppContext &ctx) {
    if (!world_.valid(selected_)) {
        ImGui::TextDisabled("Select an object in the hierarchy.");
        return;
    }
    const Entity e = selected_;
    entt::registry &reg = world_.registry;

    const bool locked = editingLocked(ctx, e);
    if (locked) ImGui::TextWrapped("Read-only until the mesh import finishes.");
    ImGui::BeginDisabled(locked);

    // Name
    if (nameBufEntity_ != e) {
        std::snprintf(nameBuf_, sizeof(nameBuf_), "%s", reg.get<Name>(e).value.c_str());
        nameBufEntity_ = e;
    }
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::InputText("##name", nameBuf_, sizeof(nameBuf_)))
        reg.get<Name>(e).value = nameBuf_;

    // Transform (relative to the parent)
    ImGui::SeparatorText("Transform");
    Transform &t = reg.get<Transform>(e);
    ImGui::DragScalarN("Position", ImGuiDataType_Double, &t.position.x, 3, 0.05f, nullptr, nullptr, "%.3f");
    // Euler angles are kept while editing so they do not jump between equivalent rotations.
    if (eulerEntity_ != e || eulerSource_ != t.rotation) {
        eulerDeg_ = glm::degrees(glm::eulerAngles(t.rotation)) + 0.0f; // + 0 turns -0 into 0 for display
        eulerEntity_ = e;
        eulerSource_ = t.rotation;
    }
    if (ImGui::DragFloat3("Rotation", &eulerDeg_.x, 0.5f, 0.0f, 0.0f, "%.1f")) {
        t.rotation = glm::normalize(glm::quat(glm::radians(eulerDeg_)));
        eulerSource_ = t.rotation;
    }
    ImGui::DragFloat3("Scale", &t.scale.x, 0.01f, 0.0f, 0.0f, "%.3f");
    if (ImGui::SmallButton("Reset transform")) {
        t = Transform{};
        eulerEntity_ = kNoEntity;
    }
    if (world_.valid(world_.parentOf(e)))
        ImGui::TextDisabled("Relative to %s", reg.get<Name>(world_.parentOf(e)).value.c_str());

    // Components
    if (PointLight *light = reg.try_get<PointLight>(e)) {
        ImGui::SeparatorText("Point Light");
        ImGui::Checkbox("Enabled", &light->enabled);
        ImGui::ColorEdit3("Color", &light->color.x, ImGuiColorEditFlags_Float);
        ImGui::DragFloat("Intensity", &light->intensity, 0.5f, 0.0f, 100000.0f, "%.1f");
        ImGui::DragFloat("Radius", &light->radius, 0.1f, 0.01f, 10000.0f, "%.2f");
        if (!lightsAvailable_) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.35f, 1.0f), "%s", lightsBlockedReason_.c_str());
            ImGui::PopTextWrapPos();
        }
        if (ImGui::SmallButton("Remove Point Light"))
            reg.remove<PointLight>(e);
    }
    if (MeshModel *mesh = reg.try_get<MeshModel>(e)) {
        ImGui::SeparatorText("Mesh");
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(std::filesystem::path(mesh->asset).filename().string().c_str());
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", resolveAsset(mesh->asset).string().c_str());
        if (mesh->placement) {
            if (ctx.imports.placements.contains(mesh->placement))
                ImGui::TextDisabled("Live mesh with %d animated part(s)", mesh->actorCount);
            else ImGui::TextDisabled("Loading. See Assets (F4).");
        } else if (mesh->firstActor < 0) {
            ImGui::TextDisabled("Not in the built scene yet.");
        } else {
            ImGui::TextDisabled("%d animated part(s), %d static mesh(es)", mesh->actorCount, mesh->staticTiles);
            if (mesh->staticTiles > 0)
                ImGui::TextDisabled("Animated parts follow this object at once. Static meshes move when the scene is rebuilt.");
        }
        if (!mesh->placement && !composedActive_)
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.35f, 1.0f), "Another scene is open, so this mesh is not shown. Rebuild the scene to show it.");
        ImGui::PopTextWrapPos();
        ImGui::BeginDisabled(buildJob_.valid());
        if (!mesh->placement && ImGui::SmallButton("Rebuild scene"))
            wantRebuild_ = true;
        if (mesh->placement && ImGui::SmallButton("Change...")) {
            meshTarget_ = e;
            openMeshPopup_ = true;
        }
        ImGui::SameLine();
        const bool remove = ImGui::SmallButton("Remove Mesh");
        ImGui::EndDisabled();
        if (!buildLog_.empty() && ImGui::TreeNode("Scene build log")) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(buildLog_.c_str());
            ImGui::PopTextWrapPos();
            ImGui::TreePop();
        }
        if (remove)
            removeMesh(ctx, e);
    }
    if (ActorBinding *actor = reg.try_get<ActorBinding>(e)) {
        ImGui::SeparatorText("Mesh part");
        if (actor->placement) {
            auto found = ctx.imports.placements.find(actor->placement);
            if (found != ctx.imports.placements.end() && actor->actor < found->second.parts.size())
                core::drawLivePlayback(ctx, actor->placement, actor->actor, found->second.parts[actor->actor]);
        } else if (actor->actor < actorInfo_.size()) {
            const VeraActorInfo &info = actorInfo_[actor->actor];
            if (liveBindings_.contains(e))
                ImGui::TextDisabled("Scene part %u: %s", actor->actor, info.name[0] ? info.name : "(unnamed)");
            if (liveBindings_.contains(e))
                ImGui::TextDisabled("%u joints, %u morph targets, %u clips", info.joint_count, info.target_count, info.clip_count);
        }
        ImGui::Checkbox("Visible", &actor->visible);
    }

    ImGui::Separator();
    if (ImGui::BeginCombo("##add", "Add component")) {
        if (ImGui::Selectable("Point Light", false, reg.all_of<PointLight>(e) ? ImGuiSelectableFlags_Disabled : 0))
            reg.emplace<PointLight>(e);
        if (ImGui::Selectable("Mesh", false, reg.all_of<MeshModel>(e) ? ImGuiSelectableFlags_Disabled : 0)) {
            meshTarget_ = e;
            openMeshPopup_ = true;
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
}

void ObjectsModule::drawGizmo(core::AppContext &ctx) {
    const ImGuiIO &io = ImGui::GetIO();
    if (io.DisplaySize.x <= 0.0f || io.DisplaySize.y <= 0.0f)
        return;
    const ViewProjection vp = viewProjection(ctx.camera, io.DisplaySize.x / io.DisplaySize.y);
    const glm::dvec3 camPos = ctx.camera.position;
    ImDrawList *draw = ImGui::GetBackgroundDrawList();

    ImGuizmo::BeginFrame();
    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetDrawlist(draw);
    ImGuizmo::SetRect(0.0f, 0.0f, io.DisplaySize.x, io.DisplaySize.y);
    ImGuizmo::Enable(!ctx.flyMode);

    // Markers for point lights, clickable to select.
    const bool canPick = !ctx.flyMode && !io.WantCaptureMouse && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    Entity picked = kNoEntity;
    float pickedDist = 14.0f;
    for (auto [e, light] : world_.registry.view<PointLight>().each()) {
        const glm::vec3 rel = glm::vec3(glm::dvec3(world_.worldMatrix(e)[3]) - camPos);
        const glm::vec4 clip = vp.proj * vp.view * glm::vec4(rel, 1.0f);
        if (clip.w <= 0.01f)
            continue;
        const ImVec2 p((clip.x / clip.w * 0.5f + 0.5f) * io.DisplaySize.x,
                       (1.0f - (clip.y / clip.w * 0.5f + 0.5f)) * io.DisplaySize.y);
        const float a = light.enabled ? 1.0f : 0.35f;
        draw->AddCircleFilled(p, 7.0f, ImGui::ColorConvertFloat4ToU32(ImVec4(light.color.r, light.color.g, light.color.b, a)));
        draw->AddCircle(p, 8.0f, e == selected_ ? IM_COL32(255, 255, 255, 255) : IM_COL32(0, 0, 0, 200), 0, 2.0f);
        draw->AddText(ImVec2(p.x + 11.0f, p.y - 7.0f), IM_COL32(255, 255, 255, 220),
                      world_.registry.get<Name>(e).value.c_str());
        const float d = std::hypot(io.MousePos.x - p.x, io.MousePos.y - p.y);
        if (canPick && d < pickedDist) {
            picked = e;
            pickedDist = d;
        }
    }

    if (world_.valid(selected_) && !editingLocked(ctx, selected_)) {
        // Work relative to the camera so float precision holds far from the origin.
        glm::dmat4 world = world_.worldMatrix(selected_);
        world[3] -= glm::dvec4(camPos, 0.0);
        glm::mat4 model(world);

        const ImGuizmo::OPERATION op = gizmoOp_ == GizmoOp::Move ? ImGuizmo::TRANSLATE
                                       : gizmoOp_ == GizmoOp::Rotate ? ImGuizmo::ROTATE : ImGuizmo::SCALE;
        const ImGuizmo::MODE mode = (gizmoLocal_ || gizmoOp_ == GizmoOp::Scale) ? ImGuizmo::LOCAL : ImGuizmo::WORLD;
        if (ImGuizmo::Manipulate(glm::value_ptr(vp.view), glm::value_ptr(vp.proj), op, mode, glm::value_ptr(model))) {
            glm::dmat4 moved(model);
            moved[3] += glm::dvec4(camPos, 0.0);
            world_.setWorldMatrix(selected_, moved);
        }
    }
    // A click on a marker selects it unless that click went to the gizmo.
    if (picked != kNoEntity && !ImGuizmo::IsOver() && !ImGuizmo::IsUsing())
        selected_ = picked;
}

// Pick a model file for a Mesh component: one of the project's models, or any path.
void ObjectsModule::drawMeshPopup(core::AppContext &ctx) {
    if (openMeshPopup_) {
        openMeshPopup_ = false;
        modelFiles_ = project_ ? core::listModelSources(project_->assetsPath()) : std::vector<std::filesystem::path>{};
        ImGui::OpenPopup("Add mesh");
    }
    ImGui::SetNextWindowSize(ImVec2(460.0f, 0.0f), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Add mesh", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;
    std::filesystem::path chosen;
    if (project_) {
        ImGui::TextUnformatted("Models in the project");
        if (modelFiles_.empty())
            ImGui::TextDisabled("None yet. Import one in the Assets panel (F4), or give a path below.");
        if (ImGui::BeginChild("models", ImVec2(440.0f, modelFiles_.empty() ? 1.0f : 150.0f), ImGuiChildFlags_Borders)) {
            for (const std::filesystem::path &file : modelFiles_) {
                const std::string label = file.lexically_relative(project_->assetsPath()).generic_string();
                if (ImGui::Selectable(label.c_str()))
                    chosen = file;
            }
        }
        ImGui::EndChild();
    }
    ImGui::TextUnformatted("Model file");
    ImGui::SetNextItemWidth(360.0f);
    ImGui::InputTextWithHint("##mesh-path", ".glb, .gltf, .usd, .mtlx, .vera", meshPathBuf_, sizeof(meshPathBuf_));
    ImGui::SameLine();
    ImGui::BeginDisabled(meshPathBuf_[0] == '\0');
    if (ImGui::Button("Add"))
        chosen = meshPathBuf_;
    ImGui::EndDisabled();
    ImGui::TextDisabled("The model stays read-only while it loads. See Assets (F4).");
    if (!chosen.empty()) {
        if (project_ && chosen.is_relative() && !std::filesystem::exists(chosen))
            chosen = project_->projectDir / chosen;
        if (addMesh(ctx, chosen, meshTarget_))
            ImGui::CloseCurrentPopup();
    }
    if (ImGui::Button("Cancel"))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void ObjectsModule::drawEditor(core::AppContext &ctx) {
    hierarchyHovered_ = false;
    if (ctx.panelsHidden) return;
    // Gizmos project with the fly camera, so they only line up when it is the one rendering.
    if (!ctx.rendererCamera)
        drawGizmo(ctx);
    if (!showPanels_)
        return;

    const ImGuiIO &io = ImGui::GetIO();
    const float width = 330.0f;
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - width - 14.0f, 52.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(width, 330.0f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Hierarchy (F3)", &showPanels_)) {
        hierarchyHovered_ = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) ||
                            ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
        if (ImGui::Button("+ Object")) pending_ = {Pending::AddEmpty, kNoEntity, kNoEntity};
        ImGui::SameLine();
        if (ImGui::Button("+ Point Light")) pending_ = {Pending::AddLight, kNoEntity, kNoEntity};
        ImGui::SameLine();
        if (ImGui::Button("+ Mesh")) {
            meshTarget_ = kNoEntity;
            openMeshPopup_ = true;
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!world_.valid(selected_));
        if (ImGui::Button("Delete")) pending_ = {Pending::Delete, selected_, kNoEntity};
        ImGui::EndDisabled();

        if (ImGui::RadioButton("Move (1)", gizmoOp_ == GizmoOp::Move)) gizmoOp_ = GizmoOp::Move;
        ImGui::SameLine();
        if (ImGui::RadioButton("Rotate (2)", gizmoOp_ == GizmoOp::Rotate)) gizmoOp_ = GizmoOp::Rotate;
        ImGui::SameLine();
        if (ImGui::RadioButton("Scale (3)", gizmoOp_ == GizmoOp::Scale)) gizmoOp_ = GizmoOp::Scale;
        ImGui::Checkbox("Gizmo in object space", &gizmoLocal_);
#ifdef VERA_ENGINE_HAS_LIGHT_ENVIRONMENT
        if (lightsAvailable_) {
            ImGui::SameLine();
            ImGui::Checkbox("Daylight", &world_.environment.daylight);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Keep the sun and sky. Untick for night, lit by point lights only.");
        }
#endif

        ImGui::SetNextItemWidth(-104.0f);
        ImGui::InputText("##path", pathBuf_, sizeof(pathBuf_));
        ImGui::SameLine();
        if (ImGui::Button("Save")) saveTo(pathBuf_);
        ImGui::SameLine();
        if (ImGui::Button("Load")) loadFrom(pathBuf_, ctx);
        if (!status_.empty())
            ImGui::TextWrapped("%s", status_.c_str());
        if (buildJob_.valid()) {
            ImGui::TextColored(ImVec4(0.55f, 0.8f, 1.0f, 1.0f), "Building the scene...");
        } else if (sceneStale_) {
            // The mesh objects no longer match the scene the renderer has open.
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.45f, 0.1f, 1.0f));
            if (ImGui::Button("Rebuild scene"))
                wantRebuild_ = true;
            ImGui::PopStyleColor();
            ImGui::SameLine();
            ImGui::TextDisabled("Meshes changed since the scene was built.");
        }
        if (ctx.rendererCamera)
            ImGui::TextDisabled("Gizmos are hidden while the scene's own camera is in use.");
        ImGui::Separator();

        if (ImGui::BeginChild("tree")) {
            // Copy: roots_ is only edited by deferred actions, but stay safe while iterating.
            const std::vector<Entity> roots = world_.roots();
            for (Entity r : roots)
                drawHierarchyNode(r);
            if (roots.empty())
                ImGui::TextDisabled("No objects yet. Add one above.");
            // Empty space below the tree: click to deselect, drop to move to the top level.
            ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, std::max(40.0f, ImGui::GetContentRegionAvail().y)));
            if (ImGui::IsItemClicked())
                selected_ = kNoEntity;
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(kDragPayload))
                    pending_ = {Pending::Reparent, *static_cast<const Entity *>(payload->Data), kNoEntity};
                ImGui::EndDragDropTarget();
            }
        }
        ImGui::EndChild();
    }
    ImGui::End();

    drawMeshPopup(ctx);

    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - width - 14.0f, 392.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(width, 330.0f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Inspector", &showPanels_))
        drawInspector(ctx);
    ImGui::End();
}

} // namespace engine::objects

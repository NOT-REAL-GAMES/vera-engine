#pragma once
#include "core/module.hpp"
#include "objects/object_world.hpp"
#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace engine::objects {

// Game objects in the running scene: owns the ECS world, pushes object transforms and
// components to the renderer every frame, and hosts the hierarchy, inspector and
// viewport gizmos. Works on top of whichever module supplies the scene (mesh or voxel).
class ObjectsModule final : public core::Module {
  public:
    const char *name() const noexcept override { return "objects"; }
    bool parseArg(core::ArgCursor &) override;
    std::string helpText() const override;
    void configure(const core::AppOptions &, const core::ProjectConfig *, core::RendererSetup &) override;
    void start(core::AppContext &) override;
    void onEvent(const SDL_Event &, core::AppContext &) override;
    void update(core::AppContext &) override;
    void prepareFrame(core::AppContext &, VeraFrame &) override;

    ObjectWorld &world() noexcept { return world_; }

  private:
    enum class GizmoOp { Move, Rotate, Scale };
    struct Pending {
        enum Kind { None, AddEmpty, AddLight, Delete, Reparent } kind = None;
        Entity a = kNoEntity; // target or parent
        Entity b = kNoEntity; // new parent for Reparent
    };

    ObjectWorld world_;
    std::string fileArg_;   // --objects
    bool loadedAtStartup_ = false;
    bool forceLights_ = false; // --point-lights
    bool noLights_ = false;    // --no-point-lights
    bool lightsAvailable_ = false;
    std::string lightsBlockedReason_;
    uint32_t actorCount_ = 0;
    std::vector<VeraActorInfo> actorInfo_;

    // What the renderer was last told, so only changes are sent.
    std::vector<std::array<float, 16>> sentActorMatrix_;
    std::vector<uint8_t> sentActorVisible_;
    std::vector<VeraPointLight> sentLights_;
    int sentDaylight_ = -1; // -1 = not sent yet

    // Editor state
    bool showPanels_ = true;
    bool hierarchyHovered_ = false;
    Entity selected_ = kNoEntity;
    GizmoOp gizmoOp_ = GizmoOp::Move;
    bool gizmoLocal_ = false;
    char pathBuf_[1024] = "objects.json";
    char nameBuf_[256] = "";
    Entity nameBufEntity_ = kNoEntity;
    glm::vec3 eulerDeg_{0.0f}; // inspector rotation, kept stable while editing
    glm::quat eulerSource_{1.0f, 0.0f, 0.0f, 0.0f};
    Entity eulerEntity_ = kNoEntity;
    std::string status_;
    Pending pending_;

    void adoptSceneActors(core::AppContext &);
    void syncToRenderer(core::AppContext &);
    bool subtreeHasActor(Entity e) const;
    void applyPending(core::AppContext &);
    bool saveTo(const std::filesystem::path &);
    bool loadFrom(const std::filesystem::path &, core::AppContext &);

    // objects_editor.cpp
    void drawEditor(core::AppContext &);
    void drawHierarchyNode(Entity e);
    void drawInspector(core::AppContext &);
    void drawGizmo(core::AppContext &);
};

} // namespace engine::objects

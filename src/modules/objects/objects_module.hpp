#pragma once
#include "core/asset_import.hpp"
#include "core/module.hpp"
#include "objects/object_world.hpp"
#include <array>
#include <filesystem>
#include <future>
#include <unordered_set>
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
    void chooseScene(const core::AppOptions &, const core::ProjectConfig *, core::RendererSetup &) override;
    void configure(const core::AppOptions &, const core::ProjectConfig *, core::RendererSetup &) override;
    void start(core::AppContext &) override;
    void onEvent(const SDL_Event &, core::AppContext &) override;
    void update(core::AppContext &) override;
    void prepareFrame(core::AppContext &, VeraFrame &) override;
    void stop(core::AppContext &) override;

    ObjectWorld &world() noexcept { return world_; }

    // Programmatic imports use the same queue and editing guards as the UI.
    bool addMesh(core::AppContext &, const std::filesystem::path &modelFile, Entity target);
    void removeMesh(core::AppContext &, Entity e);
    bool loadFrom(const std::filesystem::path &, core::AppContext &);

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

    // --- Legacy scene built from baked Mesh components only ---
    // One model of the composed pack on disk, as it was when the pack was built.
    struct BuiltModel {
        std::string assetKey; // file identity: path, size and modification time
        std::array<double, 16> matrix{};
        int staticTiles = 0, actors = 0, firstActor = 0;
    };
    const core::ProjectConfig *project_ = nullptr;
    std::filesystem::path composedPath_; // the pack built from the Mesh components
    struct BaseEditor {
        ObjectWorld world;
        std::vector<BuiltModel> built;
        Entity selected;
        bool wantRebuild;
    };
    std::optional<BaseEditor> beforeOpen_;
    bool discardBuild_ = false;
    std::vector<BuiltModel> built_;      // what that pack holds
    bool composedActive_ = false;        // the renderer has that pack open
    bool wantRebuild_ = false;
    std::future<core::ComposeResult> buildJob_;
    std::vector<Entity> buildEntities_;
    std::vector<core::ComposeModel> buildModels_;
    std::string buildLog_;
    bool sceneStale_ = false; // cached matchesBuilt(), refreshed a few times a second
    double staleCheckedAt_ = -1.0;
    // Actor bindings that belong to the scene the renderer has open.
    std::unordered_set<Entity> liveBindings_;
    // "Add mesh" popup
    bool openMeshPopup_ = false;
    Entity meshTarget_ = kNoEntity; // object to give the Mesh to, or none for a new object
    char meshPathBuf_[1024] = "";
    std::vector<std::filesystem::path> modelFiles_;

    void loadStartupFile(const core::AppOptions &, const core::ProjectConfig *);
    std::vector<Entity> meshEntities() const;
    Entity meshOwner(Entity e) const;
    std::filesystem::path resolveAsset(const std::string &asset) const;
    std::string storedAssetPath(const std::filesystem::path &file) const;
    std::vector<core::ComposeModel> composeModels(const std::vector<Entity> &) const;
    bool matchesBuilt() const;
    void applyBuild(const std::vector<Entity> &, const std::vector<core::ComposeModel> &, const core::ComposeResult &);
    bool readManifest();
    void writeManifest() const;
    void startBuild();
    void finishBuild(core::AppContext &);
    void bindScene(core::AppContext &);
    void restorePlacements(core::AppContext &);
    void acceptPlacement(const core::ImportEntry &, const core::LivePlacement &);
    void syncPlacements(core::AppContext &);
    bool editingLocked(const core::AppContext &, Entity) const;
    bool canDelete(Entity e) const;
    void drawMeshPopup(core::AppContext &);

    void adoptSceneActors(core::AppContext &);
    void syncToRenderer(core::AppContext &);
    void applyPending(core::AppContext &);
    bool saveTo(const std::filesystem::path &);

    // objects_editor.cpp
    void drawEditor(core::AppContext &);
    void drawHierarchyNode(Entity e);
    void drawInspector(core::AppContext &);
    void drawGizmo(core::AppContext &);
};

} // namespace engine::objects

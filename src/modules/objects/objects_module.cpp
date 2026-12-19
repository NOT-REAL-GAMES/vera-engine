#include "modules/objects/objects_module.hpp"
#include "core/imgui_overlay.hpp"

#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace engine::objects {
namespace {

// Vera takes actor transforms row-major, translation in elements 3, 7 and 11.
std::array<float, 16> toRowMajor(const glm::dmat4 &m) {
    std::array<float, 16> out{};
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            out[size_t(r * 4 + c)] = float(m[c][r]);
    return out;
}

constexpr std::array<float, 16> kIdentity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

} // namespace

bool ObjectsModule::parseArg(core::ArgCursor &c) {
    const std::string a = c.current();
    if (a == "--objects") fileArg_ = c.next();
    else if (a == "--point-lights") forceLights_ = true;
    else if (a == "--no-point-lights") noLights_ = true;
    else return false;
    return true;
}

std::string ObjectsModule::helpText() const {
    return "  --objects FILE.json          Load game objects (hierarchy, transforms, lights) from FILE and save there\n"
           "                               Default with --project: <worlds_dir>/objects.json when it exists\n"
           "  --point-lights               Require point light support and fail to start if the scene cannot provide it\n"
           "  --no-point-lights            Never enable point lights (saves a little frame time with ray tracing)\n";
}

void ObjectsModule::configure(const core::AppOptions &o, const core::ProjectConfig *project, core::RendererSetup &setup) {
    // --objects, else the project's <worlds_dir>/objects.json.
    std::filesystem::path file;
    if (!fileArg_.empty()) {
        file = fileArg_;
        if (project && file.is_relative() && !std::filesystem::exists(file))
            file = project->projectDir / file;
        if (o.headless && !std::filesystem::exists(file))
            throw std::runtime_error("--objects: file not found '" + file.string() + "'");
    } else if (project) {
        file = project->worldsPath() / "objects.json";
    }
    if (!file.empty() && !loadedAtStartup_)
        std::snprintf(pathBuf_, sizeof(pathBuf_), "%s", file.string().c_str());
    // Load once. When the editor switches scenes this runs again, and the objects in
    // memory (with any unsaved edits) carry over.
    if (!loadedAtStartup_ && !file.empty() && std::filesystem::exists(file)) {
        std::string err;
        if (!world_.load(file, &err))
            throw std::runtime_error("objects: " + err);
        std::printf("vera-engine: loaded %zu game objects from %s\n", world_.registry.storage<Name>().size(),
                    file.string().c_str());
    }

    loadedAtStartup_ = true;
    VeraConfig &cfg = setup.config;
    const bool rayTraced = cfg.scene != nullptr && (cfg.flags & VERA_ENABLE_RT) != 0;
    const bool hasLights = !world_.registry.view<PointLight>().empty();
    lightsBlockedReason_.clear();
#ifdef VERA_ENGINE_HAS_LIGHT_ENVIRONMENT
    // Vera decides at creation whether point lights can be used, so ask for them on
    // every ray traced scene. That lets a light added later simply work. Daylight is
    // kept through vera_set_daylight, and a scene that cannot take lights starts without.
    if (noLights_)
        lightsBlockedReason_ = "Point lights were switched off with --no-point-lights.";
    else if (!rayTraced)
        lightsBlockedReason_ = "Point lights need ray tracing, which is switched off (--rt 0).";
    else if (forceLights_)
        cfg.flags |= VERA_POINT_LIGHTS;
    else
        setup.optionalFlags |= VERA_POINT_LIGHTS;
#else
    // This Vera replaces daylight with point lights in mesh scenes and cannot light
    // voxel worlds, so lights are only switched on when asked for or when the loaded
    // objects need them.
    const bool voxelScene = cfg.scene != nullptr && std::strncmp(cfg.scene, "voxels", 6) == 0;
    if (voxelScene)
        lightsBlockedReason_ = "This build of the renderer does not support point lights in voxel worlds.";
    else if (noLights_)
        lightsBlockedReason_ = "Point lights were switched off with --no-point-lights.";
    else if (!rayTraced || !(forceLights_ || hasLights))
        lightsBlockedReason_ = "Not rendered in this session. Save, then start again with --rt 1 (or pass --point-lights).";
    else
        cfg.flags |= VERA_POINT_LIGHTS;
#endif
    if (hasLights && !lightsBlockedReason_.empty())
        std::fprintf(stderr, "vera-engine: point lights will not be rendered. %s\n", lightsBlockedReason_.c_str());
}

void ObjectsModule::start(core::AppContext &ctx) {
    sentLights_.clear();
    sentDaylight_ = -1;
    pending_ = {};
    actorCount_ = ctx.renderer.actorCount();
    actorInfo_.resize(actorCount_);
    for (uint32_t i = 0; i < actorCount_; ++i)
        actorInfo_[i] = ctx.renderer.actorInfo(i);
    sentActorMatrix_.assign(actorCount_, kIdentity);
    sentActorVisible_.assign(actorCount_, 1);
    adoptSceneActors(ctx);

    lightsAvailable_ = (ctx.rendererFlags & VERA_POINT_LIGHTS) != 0;
    if (!lightsAvailable_ && lightsBlockedReason_.empty())
        lightsBlockedReason_ = "This scene cannot be lit by point lights with the current render settings.";
}

// Make sure every actor of the renderer's scene is driven by exactly one object, and
// drop bindings that point at actors this scene does not have.
void ObjectsModule::adoptSceneActors(core::AppContext &ctx) {
    std::vector<uint8_t> bound(actorCount_, 0);
    std::vector<Entity> stale;
    for (auto [e, binding] : world_.registry.view<ActorBinding>().each()) {
        if (binding.actor >= actorCount_ || bound[binding.actor])
            stale.push_back(e);
        else
            bound[binding.actor] = 1;
    }
    for (Entity e : stale)
        world_.registry.remove<ActorBinding>(e);

    Entity group = kNoEntity;
    for (uint32_t i = 0; i < actorCount_; ++i) {
        if (bound[i])
            continue;
        if (group == kNoEntity)
            group = world_.create(ctx.label);
        const char *actorName = actorInfo_[i].name;
        const Entity e = world_.create(actorName[0] ? actorName : ("Actor " + std::to_string(i)).c_str(), group);
        world_.registry.emplace<ActorBinding>(e, i, true);
    }
}

bool ObjectsModule::subtreeHasActor(Entity e) const {
    if (!world_.valid(e))
        return false;
    if (world_.registry.all_of<ActorBinding>(e))
        return true;
    for (Entity c : world_.childrenOf(e))
        if (subtreeHasActor(c))
            return true;
    return false;
}

void ObjectsModule::applyPending(core::AppContext &ctx) {
    const Pending p = pending_;
    pending_ = {};
    switch (p.kind) {
    case Pending::None:
        break;
    case Pending::AddEmpty:
    case Pending::AddLight: {
        const bool light = p.kind == Pending::AddLight;
        const Entity e = world_.create(light ? "Point Light" : "Object", p.a);
        // Drop new objects a few units in front of the camera.
        glm::dmat4 m(1.0);
        m[3] = glm::dvec4(ctx.camera.position + ctx.camera.forward() * 6.0, 1.0);
        world_.setWorldMatrix(e, m);
        if (light)
            world_.registry.emplace<PointLight>(e);
        selected_ = e;
        break;
    }
    case Pending::Delete:
        if (!world_.valid(p.a))
            break;
        if (subtreeHasActor(p.a)) {
            status_ = "Mesh parts of the loaded scene cannot be deleted. Untick Visible to hide them.";
            break;
        }
        if (world_.isDescendantOf(selected_, p.a))
            selected_ = kNoEntity;
        world_.destroy(p.a);
        break;
    case Pending::Reparent:
        if (!world_.setParent(p.a, p.b))
            status_ = "An object cannot be placed under itself.";
        break;
    }
}

void ObjectsModule::syncToRenderer(core::AppContext &ctx) {
    world_.updateWorldTransforms();

    for (auto [e, binding, wt] : world_.registry.view<ActorBinding, WorldTransform>().each()) {
        if (binding.actor >= actorCount_)
            continue;
        const std::array<float, 16> m = toRowMajor(wt.matrix);
        if (m != sentActorMatrix_[binding.actor]) {
            ctx.renderer.setActorTransform(binding.actor, m);
            sentActorMatrix_[binding.actor] = m;
        }
        if (uint8_t(binding.visible) != sentActorVisible_[binding.actor]) {
            ctx.renderer.setActorVisible(binding.actor, binding.visible);
            sentActorVisible_[binding.actor] = uint8_t(binding.visible);
        }
    }

    if (!lightsAvailable_)
        return;
#ifdef VERA_ENGINE_HAS_LIGHT_ENVIRONMENT
    // Sun and sky on or off. Mesh packs start at night, so this is always sent once.
    if (sentDaylight_ != int(world_.environment.daylight)) {
        ctx.renderer.setDaylight(world_.environment.daylight);
        sentDaylight_ = int(world_.environment.daylight);
    }
#endif
    std::vector<VeraPointLight> lights;
    for (auto [e, light, wt] : world_.registry.view<PointLight, WorldTransform>().each()) {
        if (!light.enabled || light.intensity <= 0.0f || light.radius <= 0.0f)
            continue;
        VeraPointLight l{};
        for (int i = 0; i < 3; ++i) {
            l.position[i] = float(wt.matrix[3][i]);
            l.intensity[i] = light.color[i] * light.intensity;
        }
        l.radius = light.radius;
        lights.push_back(l);
    }
    // Replacing the list resets Vera's lighting history, so only send real changes.
    const bool same = lights.size() == sentLights_.size() &&
                      (lights.empty() || std::memcmp(lights.data(), sentLights_.data(), lights.size() * sizeof(VeraPointLight)) == 0);
    if (!same) {
        ctx.renderer.setPointLights(lights);
        sentLights_ = std::move(lights);
    }
}

bool ObjectsModule::saveTo(const std::filesystem::path &file) {
    std::string err;
    if (!world_.save(file, &err)) {
        status_ = "Save failed: " + err;
        return false;
    }
    status_ = "Saved " + file.filename().string();
    return true;
}

bool ObjectsModule::loadFrom(const std::filesystem::path &file, core::AppContext &ctx) {
    std::string err;
    if (!world_.load(file, &err)) {
        status_ = "Load failed: " + err;
        return false;
    }
    selected_ = kNoEntity;
    nameBufEntity_ = eulerEntity_ = kNoEntity;
    adoptSceneActors(ctx);
    status_ = "Loaded " + file.filename().string();
    return true;
}

void ObjectsModule::onEvent(const SDL_Event &e, core::AppContext &ctx) {
    if (e.type != SDL_EVENT_KEY_DOWN || e.key.repeat || !ctx.overlay)
        return;
    const bool typing = ctx.overlay->wantCaptureKeyboard();
    if (e.key.key == SDLK_F3) {
        showPanels_ = !showPanels_;
    } else if (!typing && !ctx.flyMode) {
        if (e.key.key == SDLK_1) gizmoOp_ = GizmoOp::Move;
        else if (e.key.key == SDLK_2) gizmoOp_ = GizmoOp::Rotate;
        else if (e.key.key == SDLK_3) gizmoOp_ = GizmoOp::Scale;
        else if (e.key.key == SDLK_DELETE && hierarchyHovered_ && world_.valid(selected_))
            pending_ = {Pending::Delete, selected_, kNoEntity};
    }
}

void ObjectsModule::update(core::AppContext &ctx) {
    if (!world_.valid(selected_))
        selected_ = kNoEntity;
    drawEditor(ctx);
    applyPending(ctx);
}

void ObjectsModule::prepareFrame(core::AppContext &ctx, VeraFrame &) { syncToRenderer(ctx); }

} // namespace engine::objects

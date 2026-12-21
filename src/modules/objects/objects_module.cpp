#include "modules/objects/objects_module.hpp"
#include "core/imgui_overlay.hpp"
#include "core/json.hpp"

#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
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

namespace fs = std::filesystem;

std::array<double, 16> toRowMajorDouble(const glm::dmat4 &m) {
    std::array<double, 16> out{};
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            out[size_t(r * 4 + c)] = m[c][r];
    return out;
}

// Identifies a model file and its contents well enough to notice an edit.
std::string assetKeyFor(const fs::path &file) {
    std::error_code ec;
    const fs::path canon = fs::weakly_canonical(file, ec);
    const auto size = fs::file_size(file, ec);
    const auto time = fs::last_write_time(file, ec);
    return (ec ? file : canon).generic_string() + "|" + std::to_string(ec ? 0 : size) + "|" +
           std::to_string(ec ? 0 : time.time_since_epoch().count());
}

bool sameMatrix(const std::array<double, 16> &a, const std::array<double, 16> &b) {
    for (size_t i = 0; i < 16; ++i)
        if (std::abs(a[i] - b[i]) > 1e-6)
            return false;
    return true;
}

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

// --objects, else the project's <worlds_dir>/objects.json. Loaded once: when the editor
// switches scenes the objects in memory (with any unsaved edits) carry over.
void ObjectsModule::loadStartupFile(const core::AppOptions &o, const core::ProjectConfig *project) {
    if (loadedAtStartup_)
        return;
    loadedAtStartup_ = true;
    fs::path file;
    if (!fileArg_.empty()) {
        file = fileArg_;
        if (project && file.is_relative() && !fs::exists(file))
            file = project->projectDir / file;
        if (o.headless && !fs::exists(file))
            throw std::runtime_error("--objects: file not found '" + file.string() + "'");
    } else if (project) {
        file = project->worldsPath() / "objects.json";
    }
    if (!file.empty())
        std::snprintf(pathBuf_, sizeof(pathBuf_), "%s", file.string().c_str());
    if (!file.empty() && fs::exists(file)) {
        std::string err;
        if (!world_.load(file, &err))
            throw std::runtime_error("objects: " + err);
        std::printf("vera-engine: loaded %zu game objects from %s\n", world_.registry.storage<Name>().size(),
                    file.string().c_str());
    }
}

// Legacy mesh records without live placement IDs still use the saved composed
// scene. Live records restore independently after the base world starts.
void ObjectsModule::chooseScene(const core::AppOptions &o, const core::ProjectConfig *project, core::RendererSetup &setup) {
    setup.requiresWorld = true;
    project_ = project;
    loadStartupFile(o, project);
    if (composedPath_.empty()) {
        std::error_code ec;
        composedPath_ = project ? project->worldsPath() / "scene.vera"
                                : fs::temp_directory_path(ec) / "vera-engine" / "scene.vera";
    }
    const std::vector<Entity> meshes = meshEntities();
    if (meshes.empty() || setup.sceneOverride || setup.sceneFromCommandLine)
        return;
    if (o.headless && o.headlessTarget != "scene")
        return;
    // Reuse the pack from an earlier session when it still matches the objects.
    std::error_code ec;
    if (built_.empty())
        readManifest();
    if (!matchesBuilt() || !fs::is_regular_file(composedPath_, ec)) {
        std::printf("vera-engine: building the scene from %zu mesh object(s)...\n", meshes.size());
        std::fflush(stdout);
        const std::vector<core::ComposeModel> models = composeModels(meshes);
        const core::ComposeResult r = core::composeScene(models, composedPath_);
        if (!r.ok) {
            std::fprintf(stderr, "vera-engine: could not build the scene from the mesh objects:\n%s\n", r.log.c_str());
            buildLog_ = r.log;
            status_ = "The scene could not be built from the mesh objects. See the log in the Inspector.";
            return;
        }
        applyBuild(meshes, models, r);
    } else {
        // Same pack as before: line the objects up with where its models are.
        core::ComposeResult r;
        r.ok = true;
        std::vector<core::ComposeModel> models = composeModels(meshes);
        for (size_t i = 0; i < built_.size(); ++i) {
            r.models.push_back({built_[i].staticTiles, built_[i].actors, built_[i].firstActor});
            models[i].matrix = built_[i].matrix;
        }
        applyBuild(meshes, models, r);
    }
    setup.sceneOverride = composedPath_.string();
}

void ObjectsModule::configure(const core::AppOptions &o, const core::ProjectConfig *project, core::RendererSetup &setup) {
    loadStartupFile(o, project);
    VeraConfig &cfg = setup.config;
    const bool rayTraced = (cfg.scene || setup.requiresWorld) && (cfg.flags & VERA_ENABLE_RT) != 0;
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

void ObjectsModule::bindScene(core::AppContext &ctx) {
    sentLights_.clear();
    sentDaylight_ = -1;
    pending_ = {};
    actorCount_ = ctx.renderer.actorCount();
    actorInfo_.resize(actorCount_);
    for (uint32_t i = 0; i < actorCount_; ++i)
        actorInfo_[i] = ctx.renderer.actorInfo(i);
    sentActorMatrix_.assign(actorCount_, kIdentity);
    sentActorVisible_.assign(actorCount_, 1);
    {
        std::error_code ec;
        composedActive_ = !ctx.sceneSpec.empty() && !composedPath_.empty() &&
                          fs::equivalent(ctx.sceneSpec, composedPath_, ec);
    }
    staleCheckedAt_ = -1.0;
    if (!world_.environment.standalone) adoptSceneActors(ctx);
    restorePlacements(ctx);

    lightsAvailable_ = (ctx.rendererFlags & VERA_POINT_LIGHTS) != 0;
    if (!lightsAvailable_ && lightsBlockedReason_.empty())
        lightsBlockedReason_ = "This scene cannot be lit by point lights with the current render settings.";
}

void ObjectsModule::start(core::AppContext &ctx) {
    bindScene(ctx);
    ctx.imports.restoreEditor = [this, &ctx] {
        if (beforeOpen_) {
            world_ = std::move(beforeOpen_->world);
            built_ = std::move(beforeOpen_->built);
            selected_ = beforeOpen_->selected;
            wantRebuild_ = beforeOpen_->wantRebuild;
            beforeOpen_.reset();
        } else {
            world_.clear();
            selected_ = kNoEntity;
        }
        nameBufEntity_ = eulerEntity_ = kNoEntity;
        if (lightsAvailable_ && !sentLights_.empty()) ctx.renderer.setPointLights({});
        bindScene(ctx);
    };
    ctx.imports.visibilityChanged = [this](uint64_t id, uint32_t index, bool visible) {
        for (auto [e, part] : world_.registry.view<ActorBinding>().each())
            if (part.placement == id && part.actor == index) part.visible = visible;
    };
    ctx.imports.targetMatrix = [this](const core::ImportEntry &job, core::AssetMatrix &matrix) {
        const auto e = Entity(*job.target);
        if (!world_.valid(e)) return false;
        const auto *m = world_.registry.try_get<MeshModel>(e);
        if ((m && (!m->placement || m->placement != job.placement)) || (!m && job.restore))
            return false;
        matrix = toRowMajor(world_.worldMatrix(e));
        return true;
    };
    ctx.imports.accepted = [this](const core::ImportEntry &job, const core::LivePlacement &model) {
        acceptPlacement(job, model);
    };
}

// Only legacy models belong to the composer. Never bake or stale-check a live
// placement, including the first addition and the last removal.
std::vector<Entity> ObjectsModule::meshEntities() const {
    std::vector<Entity> out;
    auto visit = [&](auto &&self, Entity e) -> void {
        if (const auto *m = world_.registry.try_get<MeshModel>(e); m && !m->placement)
            out.push_back(e);
        for (Entity c : world_.childrenOf(e))
            self(self, c);
    };
    for (Entity r : world_.roots())
        visit(visit, r);
    return out;
}

// The nearest object at or above e that has a Mesh component.
Entity ObjectsModule::meshOwner(Entity e) const {
    for (Entity p = e; world_.valid(p); p = world_.parentOf(p))
        if (world_.registry.all_of<MeshModel>(p))
            return p;
    return kNoEntity;
}

fs::path ObjectsModule::resolveAsset(const std::string &asset) const {
    const fs::path p = asset;
    if (p.is_absolute() || !project_)
        return p;
    return project_->projectDir / p;
}

// Project-relative when the file is inside the project, so the project can be moved.
std::string ObjectsModule::storedAssetPath(const fs::path &file) const {
    std::error_code ec;
    const fs::path abs = fs::weakly_canonical(fs::absolute(file, ec), ec);
    if (project_) {
        const fs::path rel = abs.lexically_relative(fs::weakly_canonical(project_->projectDir, ec));
        if (!rel.empty() && rel.native()[0] != '.')
            return rel.generic_string();
    }
    return abs.generic_string();
}

std::vector<core::ComposeModel> ObjectsModule::composeModels(const std::vector<Entity> &meshes) const {
    std::vector<core::ComposeModel> out;
    for (Entity e : meshes)
        out.push_back({resolveAsset(world_.registry.get<MeshModel>(e).asset), toRowMajorDouble(world_.worldMatrix(e))});
    return out;
}

// True when the pack on disk was built from the same models as the Mesh objects now.
// A model with static meshes must also stand where it stood, because those are baked.
bool ObjectsModule::matchesBuilt() const {
    const std::vector<Entity> meshes = meshEntities();
    if (meshes.size() != built_.size())
        return false;
    for (size_t i = 0; i < meshes.size(); ++i) {
        const MeshModel &m = world_.registry.get<MeshModel>(meshes[i]);
        if (assetKeyFor(resolveAsset(m.asset)) != built_[i].assetKey)
            return false;
        if (built_[i].staticTiles > 0 && !sameMatrix(toRowMajorDouble(world_.worldMatrix(meshes[i])), built_[i].matrix))
            return false;
    }
    return true;
}

// Record a finished build: where each model's actors are, and move the part objects'
// bindings from the old actor numbers to the new ones.
void ObjectsModule::applyBuild(const std::vector<Entity> &meshes, const std::vector<core::ComposeModel> &models,
                               const core::ComposeResult &result) {
    built_.clear();
    // Collect first: bindings are edited below.
    std::vector<std::pair<Entity, Entity>> parts; // (part, owner)
    for (auto [e, binding] : world_.registry.view<ActorBinding>().each()) {
        if (binding.placement) continue;
        const Entity owner = meshOwner(e);
        if (owner != kNoEntity)
            parts.emplace_back(e, owner);
    }
    for (size_t i = 0; i < meshes.size() && i < result.models.size(); ++i) {
        const core::ComposedModel &now = result.models[i];
        built_.push_back({assetKeyFor(models[i].source), models[i].matrix, now.staticTiles, now.actors, now.firstActor});
        if (!world_.valid(meshes[i]) || !world_.registry.all_of<MeshModel>(meshes[i]))
            continue;
        MeshModel &m = world_.registry.get<MeshModel>(meshes[i]);
        for (auto [part, owner] : parts) {
            if (owner != meshes[i] || !world_.valid(part))
                continue;
            ActorBinding &binding = world_.registry.get<ActorBinding>(part);
            const int local = m.firstActor >= 0 ? int(binding.actor) - m.firstActor : -1;
            if (local >= 0 && local < m.actorCount && local < now.actors) {
                binding.actor = uint32_t(now.firstActor + local);
            } else if (world_.childrenOf(part).empty()) {
                world_.destroy(part); // a part the model no longer has
            } else {
                world_.registry.remove<ActorBinding>(part);
            }
        }
        m.firstActor = now.firstActor;
        m.actorCount = now.actors;
        m.staticTiles = now.staticTiles;
    }
    writeManifest();
}

// The manifest next to the composed pack says what it was built from, so the next
// session can reuse it instead of converting every model again.
void ObjectsModule::writeManifest() const {
    std::ostringstream os;
    os << "{\"models\": [";
    for (size_t i = 0; i < built_.size(); ++i) {
        const BuiltModel &b = built_[i];
        os << (i ? ",\n  " : "\n  ") << "{\"key\": " << core::json::quote(b.assetKey) << ", \"static_tiles\": "
           << b.staticTiles << ", \"actors\": " << b.actors << ", \"first_actor\": " << b.firstActor << ", \"matrix\": [";
        for (size_t k = 0; k < 16; ++k) {
            char buf[40];
            const auto res = std::to_chars(buf, buf + sizeof(buf), b.matrix[k]);
            os << (k ? ", " : "") << std::string(buf, res.ptr);
        }
        os << "]}";
    }
    os << "\n]}\n";
    std::ofstream ofs(composedPath_.string() + ".json", std::ios::binary);
    ofs << os.str();
}

bool ObjectsModule::readManifest() {
    built_.clear();
    std::ifstream ifs(composedPath_.string() + ".json", std::ios::binary);
    if (!ifs)
        return false;
    std::stringstream ss;
    ss << ifs.rdbuf();
    core::json::Value doc;
    std::string err;
    const core::json::Value *models = core::json::parse(ss.str(), doc, &err) ? doc.get("models") : nullptr;
    if (!models || models->type != core::json::Value::Array)
        return false;
    for (const core::json::Value &m : models->arr) {
        const core::json::Value *key = m.get("key");
        const core::json::Value *matrix = m.get("matrix");
        if (!key || key->type != core::json::Value::String || !matrix || matrix->type != core::json::Value::Array ||
            matrix->arr.size() != 16) {
            built_.clear();
            return false;
        }
        BuiltModel b;
        b.assetKey = key->str;
        for (size_t k = 0; k < 16; ++k)
            b.matrix[k] = matrix->arr[k].num;
        auto num = [&](const char *name) {
            const core::json::Value *v = m.get(name);
            return v && v->type == core::json::Value::Number ? int(v->num) : 0;
        };
        b.staticTiles = num("static_tiles");
        b.actors = num("actors");
        b.firstActor = num("first_actor");
        built_.push_back(std::move(b));
    }
    return true;
}

// Build the scene pack again in the background. finishBuild reopens the scene.
void ObjectsModule::startBuild() {
    wantRebuild_ = false;
    buildEntities_ = meshEntities();
    buildModels_ = composeModels(buildEntities_);
    buildLog_.clear();
    if (buildEntities_.empty())
        return;
    status_ = "Building the scene from " + std::to_string(buildEntities_.size()) + " mesh object(s)...";
    buildJob_ = std::async(std::launch::async, [models = buildModels_, out = composedPath_] {
        return core::composeScene(models, out);
    });
}

void ObjectsModule::finishBuild(core::AppContext &ctx) {
    const core::ComposeResult r = buildJob_.get();
    if (discardBuild_) {
        discardBuild_ = false;
        return;
    }
    buildLog_ = r.log;
    if (!r.ok) {
        status_ = "The scene could not be built. See the log in the Inspector of a mesh object.";
        return;
    }
    applyBuild(buildEntities_, buildModels_, r);
    status_ = "Scene built.";
    // The renderer loads one scene, so it starts again on the new pack.
    ctx.requestScene(composedPath_.string());
}

// Keep previews outside the ECS. Only an accepted placement becomes a Mesh
// component, so saving the world mid-conversion excludes unfinished imports.
bool ObjectsModule::addMesh(core::AppContext &ctx, const fs::path &file, Entity target) {
    if (!core::isImportableAsset(file)) {
        status_ = "Select a model file or Vera pack.";
        return false;
    }
    core::ImportRequest request;
    request.source = file;
    if (target != kNoEntity) {
        if (!world_.valid(target) || editingLocked(ctx, target)) return false;
        request.target = entt::to_integral(target);
        if (auto *m = world_.registry.try_get<MeshModel>(target)) {
            if (!m->placement) {
                status_ = "This mesh is baked into the original scene. Add the new mesh as a separate object.";
                return false;
            }
            request.placement = m->placement;
        }
    }
    ctx.imports.queue.enqueue(std::move(request));
    status_ = "Queued " + file.filename().string() + ". Track imports in Assets (F4).";
    return true;
}

bool ObjectsModule::editingLocked(const core::AppContext &ctx, Entity e) const {
    const auto *job = ctx.imports.queue.active();
    if (!job || !job->target || !world_.valid(e)) return false;
    const auto owner = Entity(*job->target);
    return world_.isDescendantOf(owner, e) || world_.isDescendantOf(e, owner);
}

void ObjectsModule::restorePlacements(core::AppContext &ctx) {
    bool open = world_.environment.standalone;
    for (auto [e, m] : world_.registry.view<MeshModel>().each()) {
        if (!m.placement) continue;
        core::ImportRequest job;
        job.source = resolveAsset(m.asset);
        job.action = open ? core::ImportAction::Open : core::ImportAction::Add;
        open = false;
        job.target = entt::to_integral(e);
        job.placement = m.placement;
        std::error_code ec;
        if (!m.pack.empty() && fs::is_regular_file(resolveAsset(m.pack), ec))
            job.savedPack = resolveAsset(m.pack);
        ctx.imports.restore(std::move(job));
    }
}

void ObjectsModule::acceptPlacement(const core::ImportEntry &job, const core::LivePlacement &live) {
    auto &reg = world_.registry;
    if (job.action == core::ImportAction::Open) {
        if (!job.restore) {
            const bool daylight = world_.environment.daylight;
            if (!world_.environment.standalone)
                beforeOpen_.emplace(std::move(world_), std::move(built_), selected_, wantRebuild_);
            world_ = ObjectWorld{};
            world_.environment.daylight = daylight;
            world_.environment.standalone = true;
        }
        selected_ = nameBufEntity_ = eulerEntity_ = meshTarget_ = kNoEntity;
        pending_ = {};
        openMeshPopup_ = false;
        actorInfo_.clear();
        liveBindings_.clear();
        actorCount_ = 0;
        built_.clear();
        discardBuild_ = buildJob_.valid();
        composedActive_ = wantRebuild_ = sceneStale_ = false;
    }
    const auto e = job.target ? Entity(*job.target) : world_.create(job.source.stem().string());
    if (!job.target) {
        glm::dmat4 matrix;
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
                matrix[c][r] = live.matrix[size_t(r * 4 + c)];
        world_.setWorldMatrix(e, matrix);
    }
    reg.emplace_or_replace<MeshModel>(e, MeshModel{storedAssetPath(live.source), -1, int(live.parts.size()), -1,
                                                 job.placement, storedAssetPath(live.pack)});
    std::vector<bool> bound(live.parts.size(), false);
    std::vector<Entity> stale;
    for (auto [child, part] : reg.view<ActorBinding>().each()) {
        if (part.placement != job.placement) continue;
        if (job.restore && part.actor < bound.size()) bound[part.actor] = true;
        else stale.push_back(child);
    }
    for (Entity child : stale) {
        if (world_.childrenOf(child).empty()) world_.destroy(child);
        else reg.remove<ActorBinding>(child);
    }
    for (uint32_t i = 0; i < live.parts.size(); ++i) {
        if (bound[i]) continue;
        const auto *name = live.parts[i].info.name;
        const auto child = world_.create(name[0] ? std::string(name) : "Part " + std::to_string(i), e);
        reg.emplace<ActorBinding>(child, i, true, job.placement);
    }
    status_ = "Ready: " + job.source.filename().string();
}

void ObjectsModule::syncPlacements(core::AppContext &ctx) {
    auto &imports = ctx.imports;
    auto *renderer = ctx.renderer.get();
    for (auto [e, m, wt] : world_.registry.view<MeshModel, WorldTransform>().each()) {
        if (!m.placement || imports.locked(m.placement)) continue;
        auto found = imports.placements.find(m.placement);
        if (found == imports.placements.end()) continue;
        auto &model = found->second;
        const auto matrix = toRowMajor(wt.matrix);
        if (model.matrix != matrix) {
            if (vera_asset_transform(renderer, m.placement, matrix.data())) model.matrix = matrix;
            else status_ = vera_error();
        }
    }
    for (auto [e, part] : world_.registry.view<ActorBinding>().each()) {
        if (!part.placement || imports.locked(part.placement)) continue;
        auto found = imports.placements.find(part.placement);
        if (found == imports.placements.end() || part.actor >= found->second.parts.size()) continue;
        auto &saved = found->second.parts[part.actor];
        // Compose relative to the owning mesh, avoiding a matrix inverse when
        // an ancestor or the mesh itself has zero scale.
        glm::dmat4 relative(1.0);
        for (auto p = e; world_.valid(p); p = world_.parentOf(p)) {
            const auto *m = world_.registry.try_get<MeshModel>(p);
            if (m && m->placement == part.placement) break;
            relative = world_.registry.get<Transform>(p).matrix() * relative;
        }
        const auto matrix = toRowMajor(relative);
        if (matrix != saved.matrix || saved.visible != part.visible) {
            if (vera_asset_actor_transform(renderer, part.placement, part.actor, matrix.data(), part.visible)) {
                saved.matrix = matrix;
                saved.visible = part.visible;
            } else status_ = vera_error();
        }
    }
}

// Take the Mesh component off e, with the part objects that came from it.
void ObjectsModule::removeMesh(core::AppContext &ctx, Entity e) {
    if (!world_.valid(e) || !world_.registry.all_of<MeshModel>(e))
        return;
    const auto id = world_.registry.get<MeshModel>(e).placement;
    if (editingLocked(ctx, e) || (id && !ctx.imports.remove(ctx, id))) return;
    std::vector<Entity> parts;
    for (auto [part, binding] : world_.registry.view<ActorBinding>().each())
        if (part != e && binding.placement == id && meshOwner(part) == e)
            parts.push_back(part);
    for (Entity part : parts) {
        if (!world_.valid(part))
            continue;
        liveBindings_.erase(part);
        if (world_.childrenOf(part).empty())
            world_.destroy(part);
        else
            world_.registry.remove<ActorBinding>(part);
    }
    world_.registry.remove<MeshModel>(e);
    if (!id) wantRebuild_ = true;
}

// Make sure every actor of the renderer's scene is driven by exactly one object.
// With the composed scene open, each Mesh object gets a child per actor of its model.
// With any other scene open, the actors are grouped under one object as before, and
// the Mesh objects' parts are left alone until their scene is open again.
void ObjectsModule::adoptSceneActors(core::AppContext &ctx) {
    liveBindings_.clear();
    std::vector<uint8_t> bound(actorCount_, 0);
    std::vector<Entity> stale;
    for (auto [e, binding] : world_.registry.view<ActorBinding>().each()) {
        if (binding.placement) continue;
        const Entity owner = meshOwner(e);
        if ((owner != kNoEntity) != composedActive_)
            continue; // belongs to a scene that is not open
        bool ok = binding.actor < actorCount_ && !bound[binding.actor];
        if (ok && composedActive_) {
            const MeshModel &m = world_.registry.get<MeshModel>(owner);
            ok = m.firstActor >= 0 && int(binding.actor) >= m.firstActor && int(binding.actor) < m.firstActor + m.actorCount;
        }
        if (ok) {
            bound[binding.actor] = 1;
            liveBindings_.insert(e);
        } else {
            stale.push_back(e);
        }
    }
    for (Entity e : stale)
        world_.registry.remove<ActorBinding>(e);

    auto adopt = [&](uint32_t actor, Entity parent) {
        const char *actorName = actorInfo_[actor].name;
        const Entity e = world_.create(actorName[0] ? actorName : ("Part " + std::to_string(actor)).c_str(), parent);
        world_.registry.emplace<ActorBinding>(e, actor, true);
        liveBindings_.insert(e);
        bound[actor] = 1;
    };
    if (composedActive_) {
        for (Entity owner : meshEntities()) {
            const MeshModel m = world_.registry.get<MeshModel>(owner); // copy: create() may move storage
            for (int k = 0; k < m.actorCount; ++k) {
                const int actor = m.firstActor + k;
                if (m.firstActor >= 0 && uint32_t(actor) < actorCount_ && !bound[size_t(actor)])
                    adopt(uint32_t(actor), owner);
            }
        }
        return;
    }
    Entity group = kNoEntity;
    for (uint32_t i = 0; i < actorCount_; ++i) {
        if (bound[i])
            continue;
        if (group == kNoEntity)
            group = world_.create(ctx.label);
        adopt(i, group);
    }
}

// An object can be deleted unless that would delete a part of the loaded scene on its
// own. Deleting a whole Mesh object, parts included, is fine.
bool ObjectsModule::canDelete(Entity e) const {
    if (!world_.valid(e))
        return false;
    if (world_.registry.all_of<MeshModel>(e))
        return true;
    if (world_.registry.all_of<ActorBinding>(e))
        return false;
    for (Entity c : world_.childrenOf(e))
        if (!canDelete(c))
            return false;
    return true;
}

void ObjectsModule::applyPending(core::AppContext &ctx) {
    const Pending p = pending_;
    pending_ = {};
    if (editingLocked(ctx, p.a) || editingLocked(ctx, p.b)) {
        status_ = "This object is locked until its import finishes.";
        return;
    }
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
        if (!canDelete(p.a)) {
            status_ = "Parts of a mesh cannot be deleted on their own. Untick Visible to hide one, or delete the mesh object.";
            break;
        }
        if (world_.isDescendantOf(selected_, p.a))
            selected_ = kNoEntity;
        {
            // Deleting mesh objects changes what the scene is built from.
            bool hadMesh = false;
            for (Entity m : meshEntities())
                hadMesh = hadMesh || world_.isDescendantOf(m, p.a);
            for (auto [e, m] : world_.registry.view<MeshModel>().each())
                if (m.placement && world_.isDescendantOf(e, p.a) && !ctx.imports.remove(ctx, m.placement)) return;
            world_.destroy(p.a);
            std::erase_if(liveBindings_, [&](Entity e) { return !world_.valid(e); });
            wantRebuild_ = wantRebuild_ || hadMesh;
        }
        break;
    case Pending::Reparent:
        if (world_.valid(p.a) && world_.registry.all_of<ActorBinding>(p.a)) {
            status_ = "Mesh parts stay with their owning model.";
            break;
        }
        if (!world_.setParent(p.a, p.b))
            status_ = "An object cannot be placed under itself.";
        break;
    }
}

void ObjectsModule::syncToRenderer(core::AppContext &ctx) {
    world_.updateWorldTransforms();
    syncPlacements(ctx);

    std::vector<uint8_t> driven(actorCount_, 0);
    for (auto [e, binding, wt] : world_.registry.view<ActorBinding, WorldTransform>().each()) {
        if (binding.placement || binding.actor >= actorCount_ || !liveBindings_.contains(e))
            continue;
        driven[binding.actor] = 1;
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

    // Actors nothing drives any more (their mesh object was deleted) stay in the pack
    // until the scene is rebuilt, so hide them.
    if (composedActive_) {
        for (uint32_t i = 0; i < actorCount_; ++i) {
            if (!driven[i] && sentActorVisible_[i]) {
                ctx.renderer.setActorVisible(i, false);
                sentActorVisible_[i] = 0;
            }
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
    if (ctx.imports.busy() || buildJob_.valid()) {
        status_ = "Finish or cancel the pending jobs before loading another objects file.";
        return false;
    }
    ObjectWorld loaded;
    if (!loaded.load(file, &err)) {
        status_ = "Load failed: " + err;
        return false;
    }
    const bool returnToBase = ctx.imports.baseHidden() && !loaded.environment.standalone;
    if (returnToBase && !ctx.imports.close(ctx, false)) return false;
    world_ = std::move(loaded);
    selected_ = kNoEntity;
    nameBufEntity_ = eulerEntity_ = kNoEntity;
    if (returnToBase) {
        beforeOpen_.reset();
        bindScene(ctx);
        status_ = "Loaded " + file.filename().string();
        return true;
    }
    ctx.imports.queue.newScene();
    std::unordered_set<uint64_t> retained;
    for (auto [e, m] : world_.registry.view<MeshModel>().each()) retained.insert(m.placement);
    std::vector<uint64_t> removed;
    for (auto &[id, model] : ctx.imports.placements)
        if (!retained.contains(id)) removed.push_back(id);
    for (auto id : removed) ctx.imports.remove(ctx, id);
    restorePlacements(ctx);
    if (!world_.environment.standalone) adoptSceneActors(ctx);
    // Other mesh objects than the open scene was built from: build it again.
    wantRebuild_ = !meshEntities().empty() && !(composedActive_ && matchesBuilt());
    status_ = "Loaded " + file.filename().string();
    return true;
}

void ObjectsModule::onEvent(const SDL_Event &e, core::AppContext &ctx) {
    if (ctx.imports.openPreview() || e.type != SDL_EVENT_KEY_DOWN || e.key.repeat || !ctx.overlay)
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
    if (ctx.imports.openPreview()) return;

    if (!world_.valid(selected_))
        selected_ = kNoEntity;
    drawEditor(ctx);
    applyPending(ctx);

    if (!ctx.imports.busy() && buildJob_.valid()) {
        if (buildJob_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            finishBuild(ctx);
    } else if (!ctx.imports.busy() && wantRebuild_) {
        if (!meshEntities().empty()) {
            startBuild();
        } else {
            // The last mesh is gone: nothing to build, so leave the composed scene.
            wantRebuild_ = false;
            built_.clear();
            if (composedActive_)
                ctx.requestScene({});
        }
    }
    if (ctx.seconds - staleCheckedAt_ > 0.5 || ctx.seconds < staleCheckedAt_) {
        sceneStale_ = !meshEntities().empty() && !(composedActive_ && matchesBuilt());
        staleCheckedAt_ = ctx.seconds;
    }
}

void ObjectsModule::stop(core::AppContext &) {
    // Let a running build finish, so its files are not left half written.
    if (buildJob_.valid())
        buildJob_.wait();
}

void ObjectsModule::prepareFrame(core::AppContext &ctx, VeraFrame &) {
    if (!ctx.imports.openPreview()) syncToRenderer(ctx);
}

} // namespace engine::objects

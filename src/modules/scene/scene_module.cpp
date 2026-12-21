#include "modules/scene/scene_module.hpp"
#include "core/imgui_overlay.hpp"
#include "core/asset_controls.hpp"

#include <cstdio>
#include <filesystem>
#include <stdexcept>

namespace engine::scene {

bool SceneModule::parseArg(core::ArgCursor &c) {
    const std::string a = c.current();
    if (a == "--scene") cliScenePath_ = c.next();
    else if (a == "--camera") cameraName_ = c.next();
    else if (a == "--scene-cache") cachePath_ = c.next();
    else return false;
    return true;
}

std::string SceneModule::helpText() const {
    return "  --scene FILE                 Open a mesh scene: .vera pack, .gltf/.glb, or .usd/.usda/.usdc stage\n"
           "                               (replaces the voxel world; also the --headless-render subject)\n"
           "  --camera NAME                Start at an authored camera (USD stages and version 3 caches)\n"
           "  --scene-cache FILE.vera      Where a USD stage's streaming cache is kept\n";
}

std::string SceneModule::windowSubtitle() const {
    return active_ ? std::filesystem::path(scenePath_).filename().string() : std::string();
}

void SceneModule::chooseScene(const core::AppOptions &, const core::ProjectConfig *, core::RendererSetup &setup) {
    setup.sceneFromCommandLine = setup.sceneFromCommandLine || !cliScenePath_.empty();
}

void SceneModule::configure(const core::AppOptions &, const core::ProjectConfig *project, core::RendererSetup &setup) {
    // A scene chosen in the editor or by an import, else --scene, else the project's
    // default_scene. This runs again each time the editor switches scenes.
    if (setup.sceneOverride)
        scenePath_ = *setup.sceneOverride;
    else if (!cliScenePath_.empty())
        scenePath_ = cliScenePath_;
    else if (project && !project->defaultScene.empty())
        scenePath_ = project->defaultScenePath().string();
    else
        scenePath_.clear();
    followRoute_ = false;
    streamed_ = false;
    cameras_.clear();
    actors_.clear();
    active_ = !scenePath_.empty() && setup.config.scene == nullptr;
    if (!active_)
        return;
    // Allow project-relative scene paths, e.g. assets/meshes/town.glb
    if (project && !std::filesystem::exists(scenePath_)) {
        const std::filesystem::path rel = project->projectDir / scenePath_;
        if (std::filesystem::exists(rel))
            scenePath_ = rel.string();
    }
    if (!std::filesystem::exists(scenePath_))
        throw std::runtime_error("scene file not found '" + scenePath_ + "'");
    setup.config.scene = scenePath_.c_str();
    setup.sceneCache = cachePath_;
    setup.camera = cameraName_;
}

void SceneModule::start(core::AppContext &ctx) {
    if (!active_)
        return;
    ctx.label = std::filesystem::path(scenePath_).filename().string();
    Vera *v = ctx.renderer.get();

    // Streamed scenes answer the status query; packs do not.
    VeraSceneStatus status{};
    streamed_ = vera_scene_status(v, &status) != 0;
    if (streamed_) {
        cameras_.resize(status.camera_count);
        for (uint32_t i = 0; i < status.camera_count; ++i)
            cameras_[i] = ctx.renderer.camera(i);
    }
    const uint32_t actorCount = ctx.renderer.actorCount();
    actors_.resize(actorCount);
    for (uint32_t i = 0; i < actorCount; ++i)
        actors_[i].info = ctx.renderer.actorInfo(i);

    // Pick the starting view: --eye/--target, else the named or first authored camera,
    // else for packs the built-in route camera (headless) or a spot near the origin (interactive).
    const core::AppOptions &o = ctx.options;
    if (o.hasCustomEye) {
        ctx.camera.lookAt({o.eye[0], o.eye[1], o.eye[2]}, {o.target[0], o.target[1], o.target[2]});
    } else if (!cameras_.empty()) {
        const VeraCamera *cam = &cameras_[0];
        for (const VeraCamera &c : cameras_)
            if (!cameraName_.empty() && cameraName_ == c.name)
                cam = &c;
        const glm::dvec3 eye{cam->eye[0], cam->eye[1], cam->eye[2]};
        const glm::dvec3 target{cam->target[0], cam->target[1], cam->target[2]};
        ctx.camera.lookAt(eye, target);
        ctx.headlessEye = eye;
        ctx.headlessTarget = target;
    } else if (ctx.headless) {
        followRoute_ = true;
    } else {
        // Packs have no authored cameras. Start the fly camera a few steps back from the origin.
        ctx.camera.lookAt({0.0, 1.2, 4.0}, {0.0, 1.0, 0.0});
    }

    std::printf("vera-engine: scene '%s' (%s, %zu cameras, %zu actors)\n", scenePath_.c_str(),
                streamed_ ? "streamed" : "pack", cameras_.size(), actors_.size());
}

void SceneModule::onEvent(const SDL_Event &e, core::AppContext &ctx) {
    if ((!active_ && ctx.imports.placements.empty() && !ctx.imports.openPreview()) || e.type != SDL_EVENT_KEY_DOWN || e.key.repeat || !ctx.overlay)
        return;
    if (e.key.key == SDLK_F2 && !ctx.overlay->wantCaptureKeyboard())
        showPanel_ = !showPanel_;
}

void SceneModule::update(core::AppContext &ctx) {
    if (!active_ || ctx.imports.baseHidden()) {
        if (!ctx.panelsHidden && showPanel_ && (!ctx.imports.placements.empty() || ctx.imports.openPreview())) drawPanel(ctx);
        return;
    }
    // Taking the fly camera leaves the route.
    if (ctx.flyMode || ctx.controllerFlying)
        followRoute_ = false;
    ctx.rendererCamera = followRoute_;
#ifdef VERA_ENGINE_HAS_LIGHT_ENVIRONMENT
    // Mirror the route pose into the fly camera, so overlays line up with the image and
    // leaving the route carries on from where it was. Scenes without a readable route
    // keep the overlays hidden instead.
    VeraCamera route{};
    if (followRoute_ && vera_route_camera(ctx.renderer.get(), float(ctx.seconds), &route)) {
        ctx.camera.lookAt({route.eye[0], route.eye[1], route.eye[2]}, {route.target[0], route.target[1], route.target[2]});
        ctx.rendererCamera = false;
    }
#endif
    if (!ctx.panelsHidden && showPanel_)
        drawPanel(ctx);
}

void SceneModule::drawPanel(core::AppContext &ctx) {
    ImGui::SetNextWindowPos(ImVec2(14.0f, 14.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(360.0f, 420.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Scene (F2)", &showPanel_)) {
        ImGui::End();
        return;
    }
    ImGui::TextUnformatted(ctx.label.c_str());
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", ctx.sceneSpec.c_str());
    ImGui::TextDisabled("%.0f FPS  |  GPU %.2f ms  |  %ux%u", ctx.fps, ctx.gpuMs, ctx.extent.width, ctx.extent.height);
    ImGui::TextDisabled("Tab or right-click: fly camera (WASD / QE / Shift, wheel = speed)");

    if (auto *job = ctx.imports.queue.active(); job && job->action != core::ImportAction::Library) {
        ImGui::SeparatorText("Import");
        ImGui::TextWrapped("%s (read-only)  %s", job->source.filename().string().c_str(), job->stage.c_str());
    }
    if (!ctx.imports.openPreview()) {
        for (auto &[id, model] : ctx.imports.placements) {
            ImGui::PushID(&model);
            ImGui::SeparatorText(model.source.filename().string().c_str());
            for (uint32_t k = 0; k < model.parts.size(); ++k) {
                auto &part = model.parts[k];
                if (ImGui::TreeNode(&part, "%s", part.info.name[0] ? part.info.name : "Part")) {
                    ImGui::BeginDisabled(ctx.imports.locked(id));
                    bool visible = part.visible;
                    if (ImGui::Checkbox("Visible", &visible)) {
                        if (vera_asset_actor_transform(ctx.renderer.get(), id, k, part.matrix.data(), visible)) {
                            part.visible = visible;
                            if (ctx.imports.visibilityChanged) ctx.imports.visibilityChanged(id, k, visible);
                        } else ctx.imports.error = vera_error();
                    }
                    ImGui::EndDisabled();
                    core::drawLivePlayback(ctx, id, k, part);
                    ImGui::TreePop();
                }
            }
            ImGui::PopID();
        }
    }
    if (!active_ || ctx.imports.baseHidden()) {
        ImGui::End();
        return;
    }

    if (streamed_) {
        VeraSceneStatus s{};
        if (vera_scene_status(ctx.renderer.get(), &s)) {
            ImGui::SeparatorText("Streaming");
            ImGui::Text("Import: %u / %u groups%s", s.completed_groups, s.total_groups, s.complete ? " (complete)" : "");
            ImGui::Text("Pages resident: %u / %u", s.resident_pages, s.total_pages);
            ImGui::Text("Instances: %u   Meshlets: %u", s.active_instances, s.visible_meshlets);
        }
    } else {
        ImGui::SeparatorText("Camera");
        ImGui::Checkbox("Follow the scene's route camera", &followRoute_);
    }

    if (!cameras_.empty()) {
        ImGui::SeparatorText("Cameras");
        for (size_t i = 0; i < cameras_.size(); ++i) {
            const VeraCamera &c = cameras_[i];
            ImGui::PushID(int(i));
            if (ImGui::Selectable(c.name[0] ? c.name : "(unnamed)"))
                ctx.camera.lookAt({c.eye[0], c.eye[1], c.eye[2]}, {c.target[0], c.target[1], c.target[2]});
            ImGui::PopID();
        }
    }

    if (!actors_.empty()) {
        ImGui::SeparatorText("Actors");
        for (size_t i = 0; i < actors_.size(); ++i) {
            Actor &a = actors_[i];
            ImGui::PushID(int(i));
            if (ImGui::TreeNode("actor", "%s", a.info.name[0] ? a.info.name : "(unnamed)")) {
                ImGui::TextDisabled("%u joints, %u morph targets, %u clips", a.info.joint_count, a.info.target_count,
                                    a.info.clip_count);
                if (ImGui::Checkbox("Visible", &a.visible))
                    ctx.renderer.setActorVisible(uint32_t(i), a.visible);
                bool replay = false;
                if (ImGui::RadioButton("Rest pose", a.clip < 0)) {
                    a.clip = -1;
                    replay = true;
                }
                for (uint32_t k = 0; k < a.info.clip_count; ++k) {
                    char label[32];
                    std::snprintf(label, sizeof(label), "Clip %u", k);
                    if (ImGui::RadioButton(label, a.clip == int(k))) {
                        a.clip = int(k);
                        replay = true;
                    }
                }
                if (ImGui::Checkbox("Loop", &a.loop))
                    replay = true;
                if (replay)
                    ctx.renderer.playActor(uint32_t(i), a.clip < 0 ? VERA_ACTOR_CLIP_NONE : uint32_t(a.clip),
                                           float(ctx.seconds), a.loop);
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    }
    ImGui::End();
}

void SceneModule::prepareFrame(core::AppContext &ctx, VeraFrame &f) {
    if (!active_ || ctx.imports.baseHidden())
        return;
    const bool useRoute = ctx.headless ? (followRoute_ && !ctx.options.hasCustomEye) : followRoute_;
    if (useRoute) {
        f.manual_camera = 0;
        f.has_camera64 = 0;
    }
}

} // namespace engine::scene

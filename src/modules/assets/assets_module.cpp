#include "modules/assets/assets_module.hpp"
#include "core/imgui_overlay.hpp"

#include <SDL3/SDL_dialog.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace engine::assets {
namespace {

namespace fs = std::filesystem;

bool samePath(const fs::path &a, const fs::path &b) {
    std::error_code ec;
    return !a.empty() && !b.empty() && fs::equivalent(a, b, ec);
}

} // namespace

bool AssetsModule::parseArg(core::ArgCursor &c) {
    if (c.current() != std::string("--import"))
        return false;
    importArg_ = c.next();
    return true;
}

std::string AssetsModule::helpText() const {
    return "  --import FILE                Import a model (.gltf/.glb, .usd/.usda/.usdc/.usdz, .mtlx or .vera) and open it.\n"
           "                               With --project the pack is stored in the project's assets folder,\n"
           "                               otherwise next to FILE\n";
}

// Where an import of `source` is written: the project's assets folder, else next to it.
fs::path AssetsModule::destinationFor(const core::ProjectConfig *project, const fs::path &source) const {
    if (project)
        return project->assetsPath();
    std::error_code ec;
    return fs::absolute(source, ec).parent_path();
}

void AssetsModule::chooseScene(const core::AppOptions &options, const core::ProjectConfig *project, core::RendererSetup &setup) {
    setup.requiresWorld = true;
    if (project && !startupSceneRead_)
        startupScene_ = project->defaultScene;
    startupSceneRead_ = true;
    if (importArg_.empty() || importArgDone_)
        return;
    importArgDone_ = true;
    fs::path source = importArg_;
    if (project && source.is_relative() && !fs::exists(source))
        source = project->projectDir / source;
    if (!options.headless) {
        startupImport_ = source;
        return;
    }
    std::printf("vera-engine: importing %s\n", source.string().c_str());
    const core::AssetImportResult r = core::importAsset(source, destinationFor(project, source));
    if (!r.ok)
        throw std::runtime_error("--import: " + r.log);
    std::printf("vera-engine: imported to %s\n", r.output.string().c_str());
    if (!setup.sceneOverride)
        setup.sceneOverride = r.output.string();
}

void AssetsModule::start(core::AppContext &) {
    packsDirty_ = true;
}

void AssetsModule::onFilesChosen(void *self, const char *const *files, int) {
    auto *m = static_cast<AssetsModule *>(self);
    if (!files || !files[0])
        return; // cancelled or failed
    std::lock_guard lock(m->browseMutex_);
    m->browsed_ = files[0];
    m->browsePending_ = true;
}

void AssetsModule::onEvent(const SDL_Event &e, core::AppContext &ctx) {
    if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F4) {
        showPanel_ = !showPanel_;
    } else if (e.type == SDL_EVENT_DROP_FILE && e.drop.data) {
        // A file dropped on the window is imported straight away.
        showPanel_ = true;
        std::snprintf(pathBuf_, sizeof(pathBuf_), "%s", e.drop.data);
        beginImport(ctx, pathBuf_);
    }
}

void AssetsModule::beginImport(core::AppContext &ctx, const std::string &sourceText) {
    fs::path source = sourceText;
    if (ctx.project && source.is_relative() && !fs::exists(source))
        source = ctx.project->projectDir / source;
    if (!core::isImportableAsset(source)) {
        status_ = "Cannot import '" + source.filename().string() +
                  "'. Supported: .gltf, .glb, .usd, .usda, .usdc, .usdz, .mtlx, .vera";
        statusIsError_ = true;
        return;
    }
    status_.clear();
    ctx.imports.queue.enqueue({.source = source, .action = afterImport_});
}

void AssetsModule::drawQueue(core::AppContext &ctx) {
    using core::ImportState;
    auto &imports = ctx.imports;
    auto &q = imports.queue;
    if (!imports.error.empty()) ImGui::TextWrapped("%s", imports.error.c_str());
    if (q.entries().empty()) return;
    ImGui::SeparatorText("Imports");
    for (auto &job : q.entries()) {
        ImGui::PushID(&job);
        const char *action = job.action == core::ImportAction::Open ? "Open alone" :
                             job.action == core::ImportAction::Add ? "Add to scene" : "Just import";
        ImGui::Text("%s  ·  %s", job.source.filename().string().c_str(), action);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s\nDestination %llu, attempt %llu", job.source.string().c_str(),
                              static_cast<unsigned long long>(job.destination),
                              static_cast<unsigned long long>(job.attempt));
        if (job.state == ImportState::Running) {
            ImGui::ProgressBar(job.progress, ImVec2(-1.0f, 4.0f), "");
            if (job.action != core::ImportAction::Library) ImGui::TextDisabled("Read-only until ready");
        }
        if (job.held(q.current())) {
            const auto open = std::find_if(q.entries().begin(), q.entries().end(), [&](const auto &candidate) {
                return candidate.action == core::ImportAction::Open && candidate.destination == job.destination;
            });
            if (open != q.entries().end())
                ImGui::TextWrapped("Waiting for %s (scene %llu)", open->source.filename().string().c_str(),
                                   static_cast<unsigned long long>(job.destination));
            else ImGui::TextDisabled("Waiting for the original scene");
            if (open == q.entries().end() || (open->state != ImportState::Running && open->state != ImportState::Waiting)) {
                if (ImGui::SmallButton("Add to current scene")) q.redirect(job);
                ImGui::SameLine();
            }
        } else {
            if (job.state == ImportState::Failed) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, .52f, .4f, 1));
            ImGui::TextWrapped("%s", job.stage.c_str());
            if (job.state == ImportState::Failed) ImGui::PopStyleColor();
        }
        if (job.state == ImportState::Waiting || job.state == ImportState::Running) {
            if (ImGui::SmallButton("Cancel")) imports.cancel(ctx, job);
        } else if (job.state != ImportState::Done) {
            if (ImGui::SmallButton("Retry")) q.retry(job);
        }
        if (!job.log.empty() && ImGui::TreeNode("Converter output")) {
            ImGui::TextWrapped("%s", job.log.c_str());
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
}

void AssetsModule::update(core::AppContext &ctx) {
    {
        std::lock_guard lock(browseMutex_);
        if (browsePending_) {
            std::snprintf(pathBuf_, sizeof(pathBuf_), "%s", browsed_.c_str());
            browsePending_ = false;
        }
    }
    if (!startupImport_.empty()) {
        ctx.imports.queue.enqueue({.source = startupImport_, .action = core::ImportAction::Open});
        startupImport_.clear();
    }
    if (published_ != ctx.imports.published) {
        published_ = ctx.imports.published;
        packsDirty_ = true;
    }
    if (!ctx.panelsHidden && showPanel_)
        drawPanel(ctx);
}

void AssetsModule::drawPanel(core::AppContext &ctx) {
    const core::ProjectConfig *project = ctx.project;
    const bool meshOpen = !ctx.sceneSpec.empty() && ctx.sceneSpec.rfind("voxels", 0) != 0;

    ImGui::SetNextWindowPos(ImVec2(390.0f, float(ctx.extent.height) - 296.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(440.0f, 280.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Assets (F4)", &showPanel_)) {
        ImGui::End();
        return;
    }

    ImGui::SeparatorText("Import");
    ImGui::SetNextItemWidth(-140.0f);
    ImGui::InputTextWithHint("##import-path", "model file (.glb, .gltf, .usd, .mtlx, .vera)", pathBuf_, sizeof(pathBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Browse...")) {
        static const SDL_DialogFileFilter filters[] = {
            {"Models", "glb;gltf;usd;usda;usdc;usdz;mtlx;vera"},
            {"All files", "*"},
        };
        SDL_ShowOpenFileDialog(&AssetsModule::onFilesChosen, this, nullptr, filters, 2, nullptr, false);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(pathBuf_[0] == '\0');
    if (ImGui::Button("Import"))
        beginImport(ctx, pathBuf_);
    ImGui::EndDisabled();
    ImGui::TextUnformatted("Then:");
    ImGui::SameLine();
    if (ImGui::RadioButton("Add to scene", afterImport_ == core::ImportAction::Add)) afterImport_ = core::ImportAction::Add;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Make an object with a Mesh component for the model, next to what is already in the scene.");
    ImGui::SameLine();
    if (ImGui::RadioButton("Open alone", afterImport_ == core::ImportAction::Open)) afterImport_ = core::ImportAction::Open;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Keep the current scene until the new preview is ready.");
    ImGui::SameLine();
    if (ImGui::RadioButton("Just import", afterImport_ == core::ImportAction::Library)) afterImport_ = core::ImportAction::Library;
    ImGui::PushTextWrapPos(0.0f);
    if (project)
        ImGui::TextDisabled("Imports are stored in the project: %s", project->assetsPath().string().c_str());
    else
        ImGui::TextDisabled("Standalone imports use .vera-cache near the source or a temporary folder. "
                            "Start with --project to keep assets in the project.");
    ImGui::TextDisabled("You can also drop a file on the window.");
    if (!status_.empty()) {
        if (statusIsError_)
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", status_.c_str());
        else
            ImGui::TextUnformatted(status_.c_str());
    }
    ImGui::PopTextWrapPos();
    drawQueue(ctx);

    if (meshOpen) {
        ImGui::SeparatorText("Open scene");
        ImGui::TextUnformatted(ctx.imports.baseHidden() ? ctx.label.c_str() :
                               fs::path(ctx.sceneSpec).filename().string().c_str());
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", ctx.sceneSpec.c_str());
        ImGui::SameLine();
        ImGui::BeginDisabled(ctx.imports.busy());
        if (ImGui::SmallButton("Close")) {
            if (ctx.imports.baseHidden()) ctx.imports.close(ctx);
            else ctx.requestScene({});
        }
        ImGui::EndDisabled();
    }

    if (project) {
        ImGui::SeparatorText("Project assets");
        if (packsDirty_) {
            packs_ = core::listScenePacks(project->assetsPath());
            models_ = core::listModelSources(project->assetsPath());
            packsDirty_ = false;
        }
        if (ImGui::SmallButton("Refresh"))
            packsDirty_ = true;
        if (!startupScene_.empty()) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Clear startup scene")) {
                std::string err;
                if (core::setProjectDefaultScene(project->projectDir, "", &err)) {
                    startupScene_.clear();
                    status_ = "The project no longer opens a mesh scene at startup.";
                    statusIsError_ = false;
                } else {
                    status_ = err;
                    statusIsError_ = true;
                }
            }
        }
        // Model files: each can be added to the scene any number of times.
        for (size_t i = 0; i < models_.size(); ++i) {
            ImGui::PushID(int(10000 + i));
            if (ImGui::SmallButton("Add to scene"))
                ctx.addModelToScene(models_[i].string());
            ImGui::SameLine();
            ImGui::TextUnformatted(models_[i].lexically_relative(project->assetsPath()).generic_string().c_str());
            ImGui::PopID();
        }
        if (packs_.empty() && models_.empty())
            ImGui::TextDisabled("No models or packs in the assets folder yet.");
        const fs::path startupPath = startupScene_.empty() ? fs::path{} : project->projectDir / startupScene_;
        for (size_t i = 0; i < packs_.size(); ++i) {
            const fs::path &pack = packs_[i];
            const std::string rel = pack.lexically_relative(project->assetsPath()).generic_string();
            const bool isOpen = meshOpen && samePath(pack, ctx.sceneSpec);
            const bool isStartup = samePath(pack, startupPath);
            ImGui::PushID(int(i));
            ImGui::BeginDisabled(isOpen);
            if (ImGui::SmallButton("Open"))
                ctx.imports.queue.enqueue({.source = pack, .action = core::ImportAction::Open});
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::SmallButton("Add")) ctx.addModelToScene(pack.string());
            ImGui::SameLine();
            ImGui::BeginDisabled(isStartup);
            if (ImGui::SmallButton("Startup")) {
                const std::string scene = pack.lexically_relative(project->projectDir).generic_string();
                std::string err;
                if (core::setProjectDefaultScene(project->projectDir, scene, &err)) {
                    startupScene_ = scene;
                    status_ = "The project now opens " + rel + " at startup.";
                    statusIsError_ = false;
                } else {
                    status_ = err;
                    statusIsError_ = true;
                }
            }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("Open this asset when the project starts (writes default_scene to project.json).");
            ImGui::SameLine();
            ImGui::Text("%s%s%s", rel.c_str(), isOpen ? "  [open]" : "", isStartup ? "  [startup]" : "");
            ImGui::PopID();
        }
    }
    ImGui::End();
}

} // namespace engine::assets

#include "modules/assets/assets_module.hpp"
#include "core/imgui_overlay.hpp"

#include <SDL3/SDL_dialog.h>
#include <chrono>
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

void AssetsModule::chooseScene(const core::AppOptions &, const core::ProjectConfig *project, core::RendererSetup &setup) {
    if (project && !startupSceneRead_)
        startupScene_ = project->defaultScene;
    startupSceneRead_ = true;
    if (importArg_.empty() || importArgDone_)
        return;
    importArgDone_ = true;
    fs::path source = importArg_;
    if (project && source.is_relative() && !fs::exists(source))
        source = project->projectDir / source;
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

void AssetsModule::stop(core::AppContext &) {
    // A running import finishes on its own; wait so its result is not lost between scenes.
    if (job_.valid())
        job_.wait();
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
    if (job_.valid()) {
        status_ = "An import is already running.";
        statusIsError_ = true;
        return;
    }
    fs::path source = sourceText;
    if (ctx.project && source.is_relative() && !fs::exists(source))
        source = ctx.project->projectDir / source;
    if (!core::isImportableAsset(source)) {
        status_ = "Cannot import '" + source.filename().string() +
                  "'. Supported: .gltf, .glb, .usd, .usda, .usdc, .usdz, .mtlx, .vera";
        statusIsError_ = true;
        return;
    }
    const fs::path dest = destinationFor(ctx.project, source);
    jobName_ = source.filename().string();
    status_ = "Importing " + jobName_ + "...";
    statusIsError_ = false;
    log_.clear();
    // For the scene, a model stays a model file: the scene is built from every mesh
    // object's model together. The project keeps a copy under its assets folder.
    jobKeepsSource_ = afterImport_ == AfterImport::AddToScene && core::isModelSource(source);
    if (jobKeepsSource_) {
        if (!ctx.project) {
            core::AssetImportResult r;
            r.ok = true;
            r.output = source;
            r.log = "used in place (no project is open)";
            job_ = std::async(std::launch::deferred, [r] { return r; });
        } else {
            const fs::path models = ctx.project->assetsPath() / "models";
            job_ = std::async(std::launch::async, [source, models] { return core::keepModelSource(source, models); });
        }
        return;
    }
    job_ = std::async(std::launch::async, [source, dest] { return core::importAsset(source, dest); });
}

void AssetsModule::finishImport(core::AppContext &ctx) {
    const core::AssetImportResult r = job_.get();
    log_ = r.log;
    packsDirty_ = true;
    if (!r.ok) {
        status_ = "Import of " + jobName_ + " failed.";
        statusIsError_ = true;
        return;
    }
    statusIsError_ = false;
    if (jobKeepsSource_) {
        status_ = "Added " + jobName_ + " to the scene. The scene is being rebuilt.";
        ctx.addModelToScene(r.output.string());
        return;
    }
    status_ = "Imported " + jobName_ + " to " + r.output.string();
    if (afterImport_ != AfterImport::Nothing)
        ctx.requestScene(r.output.string());
}

void AssetsModule::update(core::AppContext &ctx) {
    {
        std::lock_guard lock(browseMutex_);
        if (browsePending_) {
            std::snprintf(pathBuf_, sizeof(pathBuf_), "%s", browsed_.c_str());
            browsePending_ = false;
        }
    }
    if (job_.valid() && job_.wait_for(std::chrono::seconds(0)) != std::future_status::timeout)
        finishImport(ctx);
    if (showPanel_)
        drawPanel(ctx);
}

void AssetsModule::drawPanel(core::AppContext &ctx) {
    const core::ProjectConfig *project = ctx.project;
    const bool busy = job_.valid();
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
    ImGui::BeginDisabled(busy || pathBuf_[0] == '\0');
    if (ImGui::Button("Import"))
        beginImport(ctx, pathBuf_);
    ImGui::EndDisabled();
    ImGui::TextUnformatted("Then:");
    ImGui::SameLine();
    if (ImGui::RadioButton("Add to scene", afterImport_ == AfterImport::AddToScene)) afterImport_ = AfterImport::AddToScene;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Make an object with a Mesh component for the model, next to what is already in the scene.");
    ImGui::SameLine();
    if (ImGui::RadioButton("Open alone", afterImport_ == AfterImport::OpenAlone)) afterImport_ = AfterImport::OpenAlone;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Convert it to a pack and open that as the whole scene.");
    ImGui::SameLine();
    if (ImGui::RadioButton("Just import", afterImport_ == AfterImport::Nothing)) afterImport_ = AfterImport::Nothing;
    ImGui::PushTextWrapPos(0.0f);
    if (project)
        ImGui::TextDisabled("Imports are stored in the project: %s", project->assetsPath().string().c_str());
    else
        ImGui::TextDisabled("No project is open, so models are used where they are and packs are written next "
                            "to the source file. Start with --project to keep assets in the project.");
    ImGui::TextDisabled("You can also drop a file on the window.");
    if (!status_.empty()) {
        if (statusIsError_)
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", status_.c_str());
        else
            ImGui::TextUnformatted(status_.c_str());
    }
    ImGui::PopTextWrapPos();
    if (!log_.empty() && ImGui::TreeNode("Converter output")) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(log_.c_str());
        ImGui::PopTextWrapPos();
        ImGui::TreePop();
    }

    if (meshOpen) {
        ImGui::SeparatorText("Open scene");
        ImGui::TextUnformatted(fs::path(ctx.sceneSpec).filename().string().c_str());
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", ctx.sceneSpec.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Close"))
            ctx.requestScene({});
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
                ctx.requestScene(pack.string());
            ImGui::EndDisabled();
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

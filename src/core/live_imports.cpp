#include "core/live_imports.hpp"
#include "core/module.hpp"

#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <thread>

namespace engine::core {
namespace fs = std::filesystem;
namespace {
void requireAsset(int ok) {
    if (!ok) throw std::runtime_error(vera_error());
}
}

bool LiveImports::busy() const {
    for (const auto &job : queue.entries())
        if (job.state == ImportState::Running || job.state == ImportState::Waiting) return true;
    return false;
}

void LiveImports::restore(ImportRequest request) {
    request.restore = true;
    nextPlacement_ = std::max(nextPlacement_, request.placement + 1);
    queue.enqueue(std::move(request));
}

void LiveImports::begin(AppContext &ctx, ImportEntry &job) {
    started_ = std::chrono::steady_clock::now();
    submitted_ = visible_ = 0;
    pendingRevision_ = 0;
    matrix_ = identityAssetMatrix;
    if (job.target) {
        if (!targetMatrix || !targetMatrix(job, matrix_))
            throw std::runtime_error("The target object changed or was removed.");
    } else if (job.action == ImportAction::Add) {
        const auto p = ctx.camera.position + ctx.camera.forward() * 5.0;
        matrix_[3] = float(p.x);
        matrix_[7] = float(std::min(p.y, ctx.camera.position.y - 1.0));
        matrix_[11] = float(p.z);
    }
    if (!job.placement && job.action != ImportAction::Library) {
        while (!nextPlacement_ || placements.contains(nextPlacement_)) ++nextPlacement_;
        job.placement = nextPlacement_++;
    }
    if (job.savedPack.empty())
        worker_ = std::make_unique<AssetImportJob>(job.source, ctx.project ? ctx.project->assetsPath() : fs::path{},
                                                   job.action == ImportAction::Library);
    std::printf("vera-engine: import %llu destination %llu queued %.3f s started %s\n",
                static_cast<unsigned long long>(job.attempt), static_cast<unsigned long long>(job.destination),
                std::chrono::duration<double>(started_ - job.queuedAt).count(), job.source.string().c_str());
}

bool LiveImports::rejectFrame(AppContext &ctx, const std::string &reason) {
    auto *job = queue.active();
    if (!job || !awaitingFrame_) return false;
    rollback(ctx, *job);
    return queue.finish(job->attempt, false, "Could not draw the preview. " + reason);
}

void LiveImports::rollback(AppContext &ctx, ImportEntry &job) {
    awaitingFrame_ = false;
    if (submitted_ && !vera_asset_cancel(ctx.renderer.get(), job.placement))
        error = std::string("Could not roll back import: ") + vera_error();
    if (outgoing_) {
        ctx.camera = outgoing_->camera;
        ctx.label = std::move(outgoing_->label);
        ctx.sceneSpec = std::move(outgoing_->sceneSpec);
        ctx.rendererCamera = outgoing_->rendererCamera;
        ctx.flyMode = outgoing_->flyMode;
        outgoing_.reset();
    }
    if (worker_) worker_->cancel();
    worker_.reset();
}

void LiveImports::cancel(AppContext &ctx, ImportEntry &job) {
    if (queue.active() == &job) rollback(ctx, job);
    queue.cancel(job);
}

void LiveImports::stop(AppContext &ctx) {
    for (auto &job : queue.entries())
        if (job.state == ImportState::Running || job.state == ImportState::Waiting)
            cancel(ctx, job);
    targetMatrix = {};
    accepted = {};
    restoreEditor = {};
    visibilityChanged = {};
    placements.clear();
    original_.reset();
    replaced_ = false;
    queue.newScene();
}

bool LiveImports::close(AppContext &ctx, bool restoreObjects) {
    if (busy() || !replaced_ || !original_) return false;
    if (!vera_asset_clear(ctx.renderer.get())) {
        error = vera_error();
        return false;
    }
    queue.newScene();
    placements.clear();
    replaced_ = false;
    ctx.camera = original_->camera;
    ctx.label = std::move(original_->label);
    ctx.sceneSpec = std::move(original_->sceneSpec);
    ctx.rendererCamera = original_->rendererCamera;
    ctx.flyMode = original_->flyMode;
    original_.reset();
    if (restoreObjects) {
        auto restore = restoreEditor;
        if (restore) restore();
    }
    return true;
}

bool LiveImports::remove(AppContext &ctx, uint64_t placement) {
    if (!placements.contains(placement)) return true;
    if (locked(placement) || !vera_asset_remove(ctx.renderer.get(), placement)) {
        error = locked(placement) ? "This mesh is being replaced." : vera_error();
        return false;
    }
    placements.erase(placement);
    return true;
}

void LiveImports::tick(AppContext &ctx) {
    auto *job = queue.active();
    const bool starting = !job;
    if (starting) job = queue.start();
    if (!job) return;
    try {
        if (starting) begin(ctx, *job);
        AssetImportProgress progress;
        if (worker_) progress = worker_->progress();
        else {
            // Saved packs are immutable. Reopen them without composing or converting.
            progress.source = job->source;
            progress.finalPack = job->savedPack;
            progress.complete = true;
        }
        advance(ctx, *job, progress);
    } catch (const std::exception &e) {
        const std::string reason = e.what();
        if (!queue.running(job->attempt)) throw; // a committed model is no longer reversible
        rollback(ctx, *job);
        std::fprintf(stderr, "vera-engine: import of %s failed: %s\n", job->source.string().c_str(), reason.c_str());
        queue.finish(job->attempt, false, reason);
    }
}

void LiveImports::advance(AppContext &ctx, ImportEntry &job, const AssetImportProgress &p) {
    if (!queue.running(job.attempt)) return;
    auto elapsed = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - started_).count(); };
    job.log = p.log;
    if (p.failed || p.cancelled) throw std::runtime_error(p.log.empty() ? p.stage : p.log);
    if (awaitingFrame_) return;
    if (p.complete && p.finalPack.empty()) throw std::runtime_error("Missing final pack.");
    if (job.action == ImportAction::Library) {
        job.stage = p.stage;
        if (p.complete) {
            worker_->accept();
            worker_.reset();
            queue.finish(job.attempt, true, "Imported " + p.finalPack.string());
            ++published;
        }
        return;
    }

    auto *renderer = ctx.renderer.get();
    const bool opening = job.action == ImportAction::Open;
    VeraAssetStatus status{};
    if (submitted_) {
        requireAsset(vera_asset_status(renderer, job.placement, &status));
        if (status.failed) throw std::runtime_error(status.error);
        if (status.pending || status.revision != pendingRevision_) return;
        if (visible_ != submitted_) {
            if (!visible_ && opening) {
                // Outgoing modules and all their unsaved data stay alive. Their
                // UI and input hooks stand down until commit or rollback.
                outgoing_.emplace(ctx.camera, ctx.label, ctx.sceneSpec, ctx.rendererCamera, ctx.flyMode);
                ctx.label = job.source.filename().string();
                ctx.sceneSpec = job.source.string();
                ctx.rendererCamera = false;
                const glm::dvec3 center(status.center[0], status.center[1], status.center[2]);
                const double aspect = double(ctx.extent.width) / std::max(1u, ctx.extent.height);
                const double d = std::max(0.5, 2.2 * status.radius / std::max(0.05, std::min(aspect, 1.0)));
                ctx.camera.lookAt(center + glm::dvec3(0, d * 0.1, d), center);
                if (ctx.headless && !ctx.options.hasCustomEye) {
                    ctx.headlessMinHitFraction = 0.0;
                    ctx.headlessEye = ctx.camera.position;
                    ctx.headlessTarget = center;
                }
            }
            visible_ = submitted_;
            awaitingFrame_ = true;
            job.progress = visible_ == 1 ? 0.4f : visible_ == 2 ? 0.7f : 0.95f;
            job.stage = visible_ == 3 ? "Validating model" : "Preview visible, refining";
            std::printf("vera-engine: import %llu stage %u visible after %.3f s\n",
                        static_cast<unsigned long long>(job.attempt), visible_, elapsed());
            // At least one frame to inspect or cancel each visible revision.
            return;
        }
    }

    if (visible_ == 3) {
        if (!p.complete || !queue.running(job.attempt)) return;
        LivePlacement model{p.source, p.finalPack, matrix_, {}};
        model.parts.resize(status.actor_count);
        for (uint32_t i = 0; i < status.actor_count; ++i) {
            LivePart &part = model.parts[i];
            requireAsset(vera_asset_actor_info(renderer, job.placement, i, &part.info));
            part.clip = part.info.clip_count ? 0 : -1;
        }
        if (job.target) {
            AssetMatrix m;
            if (!targetMatrix || !targetMatrix(job, m) || m != matrix_)
                throw std::runtime_error("The target changed during import.");
        }
        // The worker has already validated and staged the final files. accept()
        // only transfers ownership. The renderer starts all clips at commit.
        requireAsset(vera_asset_commit(renderer, job.placement));
        if (worker_) worker_->accept();
        worker_.reset();
        if (opening) {
            placements.clear();
            if (!replaced_) original_ = std::move(outgoing_);
            replaced_ = true;
            outgoing_.reset();
            ctx.sceneSpec = p.finalPack.string();
        }
        auto &placed = placements[job.placement] = std::move(model);
        queue.finish(job.attempt, true, "Ready");
        ++published;
        if (accepted) accepted(job, placed);
        std::printf("vera-engine: import %llu accepted after %.3f s\n",
                    static_cast<unsigned long long>(job.attempt), elapsed());
        return;
    }

    unsigned next = 0;
    fs::path pack;
    if (submitted_ < 1 && !p.preview.empty()) {
        next = 1;
        pack = p.preview;
    } else if (submitted_ < 2 && !p.detail.empty()) {
        next = 2;
        pack = p.detail;
    } else if (p.complete) {
        next = 3;
        pack = p.finalPack;
    } else {
        job.stage = (visible_ ? "Preview visible. " : "") + p.stage;
        return;
    }
    pendingRevision_ = ++revision_;
    requireAsset(vera_asset_submit(renderer, job.placement, pendingRevision_, pack.string().c_str(),
                                    matrix_.data(), opening));
    submitted_ = next;
    job.progress = next == 1 ? 0.2f : next == 2 ? 0.55f : 0.85f;
    job.stage = next == 1 ? "Preparing lit preview" : next == 2 ? "Refining geometry" : "Loading final model";
}

void LiveImports::finishHeadless(AppContext &ctx) {
    while (busy()) {
        auto *job = queue.active();
        if (!job) {
            for (auto &candidate : queue.entries()) {
                if (candidate.state != ImportState::Waiting || candidate.held(queue.current())) continue;
                job = &candidate;
                break;
            }
        }
        if (!job) throw std::runtime_error("No active scene for the saved placements.");
        // Offline restores have no swapchain. Only the final revision is captured.
        awaitingFrame_ = false;
        tick(ctx);
        if (job->state == ImportState::Failed || job->state == ImportState::Cancelled)
            throw std::runtime_error("Could not restore " + job->source.string() + ": " + job->stage);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

} // namespace engine::core

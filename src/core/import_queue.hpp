#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <optional>
#include <string>

namespace engine::core {

enum class ImportAction { Add, Open, Library };
enum class ImportState { Waiting, Running, Done, Failed, Cancelled };

// A destination survives a retry. An attempt never does. The object token is
// the complete (index + generation) ID supplied by the owning module.
struct ImportRequest {
    std::filesystem::path source;
    ImportAction action = ImportAction::Add;
    std::optional<uint32_t> target{};
    uint64_t placement = 0;
    std::filesystem::path savedPack{}; // reopen an accepted version without converting it
    bool restore = false;
};

struct ImportEntry : ImportRequest {
    uint64_t destination = 0, attempt = 0;
    ImportState state = ImportState::Waiting;
    std::string stage = "Queued", log;
    float progress = 0;
    std::chrono::steady_clock::time_point queuedAt = std::chrono::steady_clock::now();
    bool held(uint64_t current) const {
        return state == ImportState::Waiting && action == ImportAction::Add && destination != current;
    }
};

// Only one running attempt. A failed destination blocks its own additions
// but never stalls later independent work. Retries retain their FIFO slot.
class ImportQueue {
  public:
    ImportEntry &enqueue(ImportRequest request) {
        uint64_t destination = current_;
        if (request.action == ImportAction::Open) {
            destination = ++sceneSerial_;
        } else if (request.action == ImportAction::Add && (!request.target || request.restore)) {
            for (const auto &job : entries_)
                if (job.action == ImportAction::Open &&
                    (job.state == ImportState::Waiting || job.state == ImportState::Running))
                    destination = job.destination;
        }
        auto &job = entries_.emplace_back();
        static_cast<ImportRequest &>(job) = std::move(request);
        job.destination = destination;
        job.attempt = ++attemptSerial_;
        return job;
    }
    ImportEntry *start() {
        if (active_) return nullptr;
        for (auto &job : entries_) {
            if (job.state != ImportState::Waiting || job.held(current_)) continue;
            job.state = ImportState::Running;
            job.stage = "Preparing";
            return active_ = &job;
        }
        return nullptr;
    }
    bool running(uint64_t attempt) const {
        return active_ && active_->attempt == attempt &&
               (active_->action != ImportAction::Add || active_->destination == current_);
    }
    bool finish(uint64_t attempt, bool ok, std::string message) {
        if (!running(attempt)) return false;
        if (ok && active_->action == ImportAction::Open)
            current_ = active_->destination;
        active_->state = ok ? ImportState::Done : ImportState::Failed;
        active_->stage = std::move(message);
        if (ok) active_->progress = 1;
        active_ = nullptr;
        return true;
    }
    bool cancel(ImportEntry &job) {
        if (job.state != ImportState::Waiting && &job != active_) return false;
        if (active_ == &job) active_ = nullptr;
        job.state = ImportState::Cancelled;
        job.stage = "Cancelled";
        return true;
    }
    bool retry(ImportEntry &job) {
        if (job.state != ImportState::Failed && job.state != ImportState::Cancelled) return false;
        job.attempt = ++attemptSerial_;
        job.state = ImportState::Waiting;
        job.progress = 0;
        job.queuedAt = std::chrono::steady_clock::now();
        job.stage = "Queued";
        job.log.clear();
        return true;
    }
    bool redirect(ImportEntry &job) {
        if (!job.held(current_)) return false;
        job.destination = current_;
        // A target belongs to its original world. A redirected request always
        // places a fresh object, even if an entity index happens to match.
        job.target.reset();
        job.placement = 0;
        job.restore = false;
        return true;
    }
    void newScene() { current_ = ++sceneSerial_; }
    uint64_t current() const { return current_; }
    ImportEntry *active() const { return active_; }
    const std::deque<ImportEntry> &entries() const { return entries_; }
    std::deque<ImportEntry> &entries() { return entries_; }

  private:
    std::deque<ImportEntry> entries_; // push_back preserves pointers to existing jobs
    ImportEntry *active_ = nullptr;
    uint64_t sceneSerial_ = 1, current_ = 1, attemptSerial_ = 0;
};

} // namespace engine::core

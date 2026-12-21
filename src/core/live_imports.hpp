#pragma once
#include "core/asset_import.hpp"
#include "core/fly_camera.hpp"
#include "core/import_queue.hpp"

#include <vera/vera.h>
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace engine::core {

struct AppContext;
using AssetMatrix = std::array<float, 16>;
inline constexpr AssetMatrix identityAssetMatrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

struct LivePart {
    VeraActorInfo info{};
    int clip = -1;
    bool loop = false;
    AssetMatrix matrix = identityAssetMatrix;
    bool visible = true;
};

struct LivePlacement {
    std::filesystem::path source, pack;
    AssetMatrix matrix = identityAssetMatrix;
    std::vector<LivePart> parts;
};

// Lives exactly as long as a renderer session. The renderer owns the reversible
// GPU revision; the editor keeps the outgoing world intact until commit.
class LiveImports {
  public:
    ImportQueue queue;
    std::map<uint64_t, LivePlacement> placements;
    // The objects module supplies target transforms and adopts accepted models.
    std::function<bool(const ImportEntry &, AssetMatrix &)> targetMatrix;
    std::function<void(const ImportEntry &, const LivePlacement &)> accepted;
    std::function<void()> restoreEditor;
    std::function<void(uint64_t, uint32_t, bool)> visibilityChanged;
    std::string error;
    uint64_t published = 0;

    void tick(AppContext &ctx);
    // A prepared revision must survive an actual frame before it can advance.
    void frameSubmitted() { awaitingFrame_ = false; }
    bool rejectFrame(AppContext &ctx, const std::string &reason);
    void cancel(AppContext &ctx, ImportEntry &job);
    void stop(AppContext &ctx);
    bool close(AppContext &ctx, bool restoreObjects = true);
    bool remove(AppContext &ctx, uint64_t placement);
    void restore(ImportRequest request);
    bool openPreview() const { return outgoing_.has_value(); }
    bool baseHidden() const { return replaced_ || openPreview(); }
    bool locked(uint64_t id) const {
        return id && queue.active() && queue.active()->placement == id;
    }
    bool busy() const;
    void finishHeadless(AppContext &ctx);

  private:
    struct Outgoing {
        FlyCamera camera;
        std::string label, sceneSpec;
        bool rendererCamera, flyMode;
    };
    std::optional<Outgoing> outgoing_, original_;
    std::unique_ptr<AssetImportJob> worker_;
    uint64_t nextPlacement_ = 1, revision_ = 0, pendingRevision_ = 0;
    unsigned submitted_ = 0, visible_ = 0;
    AssetMatrix matrix_ = identityAssetMatrix;
    bool replaced_ = false, awaitingFrame_ = false;
    std::chrono::steady_clock::time_point started_;

    void begin(AppContext &, ImportEntry &);
    void advance(AppContext &, ImportEntry &, const AssetImportProgress &);
    void rollback(AppContext &, ImportEntry &);
};

} // namespace engine::core

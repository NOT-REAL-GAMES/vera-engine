#pragma once
#include <array>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace engine::core {

// Preview and detail are immutable revisions available until accept or cancel.
// On complete, source and finalPack can be retained together with accept().
// A completed conversion can still be cancelled until the renderer accepts it.
struct AssetImportProgress {
    std::filesystem::path source, preview, detail, finalPack;
    std::string stage, log;
    bool complete = false, failed = false, cancelled = false;
};

// One conversion attempt. The caller schedules attempts and accepts the current
// revision after its renderer handoff. Abandoned attempts clean up asynchronously.
class AssetImportJob {
  public:
    explicit AssetImportJob(std::filesystem::path source, std::filesystem::path projectAssets = {},
                            bool libraryOnly = false);
    ~AssetImportJob();
    AssetImportJob(const AssetImportJob &) = delete;
    AssetImportJob &operator=(const AssetImportJob &) = delete;
    AssetImportProgress progress() const;
    void cancel() noexcept;
    void accept() noexcept;

  private:
    struct State;
    std::shared_ptr<State> state_;
};

// Result of bringing one asset into a folder as a Vera pack.
struct AssetImportResult {
    bool ok = false;
    std::filesystem::path output; // the .vera pack written
    std::string log;              // converter output, or the reason it failed
};

// True for files Vera opens directly as a mesh scene (.vera packs).
bool isScenePack(const std::filesystem::path &file);
// True for files importAsset accepts: packs, glTF/GLB, USD and MaterialX.
bool isImportableAsset(const std::filesystem::path &file);

// Bring `source` into `destDir` as <name>.vera (name defaults to the source's stem).
// A pack is copied. Anything else is converted with Vera's asset tool, which needs
// Python with the packages in Vera's tools/asset-requirements.txt. Blocks until done,
// so call it off the UI thread. An existing pack of the same name is replaced.
AssetImportResult importAsset(const std::filesystem::path &source, const std::filesystem::path &destDir,
                              std::string name = {});

// True for model files a scene can be composed from: glTF/GLB, USD and MaterialX.
// (Packs are already built scenes and cannot be taken apart again.)
bool isModelSource(const std::filesystem::path &file);
// Model source files under `dir`, searched recursively, sorted by path.
std::vector<std::filesystem::path> listModelSources(const std::filesystem::path &dir);

// Copy a model source into `destDir`, with the buffers and images a .gltf refers to,
// so a project keeps the models its scene is built from. Returns the copy's path in
// `output`. A file already inside destDir is left where it is.
AssetImportResult keepModelSource(const std::filesystem::path &source, const std::filesystem::path &destDir);

// One model of a composed scene, with where it stands (row-major 4x4).
struct ComposeModel {
    std::filesystem::path source;
    std::array<double, 16> matrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};
// Where a model ended up in the composed pack.
struct ComposedModel {
    int staticTiles = 0; // static meshes, baked at the model's matrix
    int actors = 0;      // skinned or morphing meshes, placed at run time
    int firstActor = 0;  // index of its first actor in the pack
};
struct ComposeResult {
    bool ok = false;
    std::string log;
    std::vector<ComposedModel> models; // one per input, in order
};
// Legacy offline composition for older projects. Interactive imports use
// AssetImportJob and live placements. Blocks until done, using the same Python as importAsset.
ComposeResult composeScene(const std::vector<ComposeModel> &models, const std::filesystem::path &output);

// Packs under `dir`, searched recursively, sorted by path.
std::vector<std::filesystem::path> listScenePacks(const std::filesystem::path &dir);

} // namespace engine::core

#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace engine::core {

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

// Packs under `dir`, searched recursively, sorted by path.
std::vector<std::filesystem::path> listScenePacks(const std::filesystem::path &dir);

} // namespace engine::core

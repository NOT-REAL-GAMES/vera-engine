#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace engine::core {

// Lightweight game-project manifest (<project_dir>/project.json) used by
// the --project <dir> mode so a game repo (e.g. Merun) owns its
// content (biome graphs, palettes, worlds, mesh scenes, assets) and chooses which
// engine modules it uses, while the engine stays generic.
struct ProjectConfig {
    std::filesystem::path projectDir;   // absolute, normalized project root
    std::string name = "Project";
    int version = 1;
    std::string biomesDir = "biomes";
    std::string palettesDir = "palettes";
    std::string worldsDir = "worlds";
    std::string assetsDir = "assets";
    std::string defaultBiome;           // relative to projectDir (may be empty)
    std::string defaultScene;           // mesh scene opened at startup, relative to projectDir (may be empty)
    // Engine modules this project uses, by name ("scene", "voxel", "biome", ...).
    // When the manifest has no "modules" list every built module is available,
    // which is how version 1 manifests (voxel + biome projects) keep working.
    bool hasModuleList = false;
    std::vector<std::string> modules;
    bool usesModule(const std::string &moduleName) const {
        if (!hasModuleList) return true;
        for (const auto &m : modules)
            if (m == moduleName) return true;
        return false;
    }

    std::filesystem::path biomesPath() const { return projectDir / biomesDir; }
    std::filesystem::path palettesPath() const { return projectDir / palettesDir; }
    std::filesystem::path worldsPath() const { return projectDir / worldsDir; }
    std::filesystem::path assetsPath() const { return projectDir / assetsDir; }
    std::filesystem::path defaultScenePath() const {
        return defaultScene.empty() ? std::filesystem::path{} : (projectDir / defaultScene).lexically_normal();
    }
    std::filesystem::path defaultBiomePath() const {
        return defaultBiome.empty() ? std::filesystem::path{} : (projectDir / defaultBiome).lexically_normal();
    }
    // <projectDir>/<biomesDir>/<fileName>
    std::filesystem::path biomeFilePath(const std::string &fileName) const {
        return (biomesPath() / fileName).lexically_normal();
    }
};

// Load <projectDir>/project.json. Returns false with a message in *error when the
// directory, manifest, or JSON is missing/invalid.
bool loadProjectConfig(const std::filesystem::path &projectDir, ProjectConfig &out, std::string *error = nullptr);

// Set (or with an empty string clear) "default_scene" in <projectDir>/project.json,
// leaving the rest of the manifest text as it is. `scene` is relative to projectDir.
bool setProjectDefaultScene(const std::filesystem::path &projectDir, const std::string &scene,
                            std::string *error = nullptr);
// The same edit on a manifest document (exposed for tests).
std::string withDefaultScene(const std::string &manifestJson, const std::string &scene);

// Parse a project.json document (exposed for tests).
bool parseProjectConfigJson(const std::string &json, ProjectConfig &out, std::string *error = nullptr);

// Sorted list of *.json files directly inside <projectDir>/<biomesDir> (absolute paths).
std::vector<std::filesystem::path> listProjectBiomes(const ProjectConfig &cfg);

} // namespace engine::core

#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace engine::graph {

// Lightweight game-project manifest (<project_dir>/project.json) used by
// vera-engine's --project <dir> mode so a game repo (e.g. Merun) owns its
// biome graphs, palettes, worlds, and assets while the engine stays generic.
struct ProjectConfig {
    std::filesystem::path projectDir;   // absolute, normalized project root
    std::string name = "Project";
    int version = 1;
    std::string biomesDir = "biomes";
    std::string palettesDir = "palettes";
    std::string worldsDir = "worlds";
    std::string assetsDir = "assets";
    std::string defaultBiome;           // relative to projectDir (may be empty)

    std::filesystem::path biomesPath() const { return projectDir / biomesDir; }
    std::filesystem::path palettesPath() const { return projectDir / palettesDir; }
    std::filesystem::path worldsPath() const { return projectDir / worldsDir; }
    std::filesystem::path assetsPath() const { return projectDir / assetsDir; }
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

// Parse a project.json document (exposed for tests).
bool parseProjectConfigJson(const std::string &json, ProjectConfig &out, std::string *error = nullptr);

// Sorted list of *.json files directly inside <projectDir>/<biomesDir> (absolute paths).
std::vector<std::filesystem::path> listProjectBiomes(const ProjectConfig &cfg);

} // namespace engine::graph

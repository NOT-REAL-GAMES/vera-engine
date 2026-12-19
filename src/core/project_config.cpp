#include "core/project_config.hpp"
#include "core/json.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>
#include <system_error>
#include <unordered_map>

namespace engine::core {
namespace {

// Self-contained minimal JSON reader (same style as biome_json.cpp; no external deps).
using JVal = json::Value;

void readStringField(const JVal &root, const char *key, std::string &dst, std::string *error, bool &ok) {
    const JVal *v = root.get(key);
    if (!v) return;
    if (v->type != JVal::String) {
        if (error) *error = std::string("project.json: '") + key + "' must be a string";
        ok = false;
        return;
    }
    if (!v->str.empty())
        dst = v->str;
}

} // namespace

bool parseProjectConfigJson(const std::string &json, ProjectConfig &out, std::string *error) {
    JVal root;
    std::string parseErr;
    if (!json::parse(json, root, &parseErr)) {
        if (error) *error = "project.json: " + parseErr;
        return false;
    }
    if (root.type != JVal::Object) {
        if (error) *error = "project.json: root must be a JSON object";
        return false;
    }
    ProjectConfig cfg = out; // keep projectDir
    if (!cfg.projectDir.empty() && !cfg.projectDir.filename().empty())
        cfg.name = cfg.projectDir.filename().string();
    bool ok = true;
    readStringField(root, "name", cfg.name, error, ok);
    readStringField(root, "biomes_dir", cfg.biomesDir, error, ok);
    readStringField(root, "palettes_dir", cfg.palettesDir, error, ok);
    readStringField(root, "worlds_dir", cfg.worldsDir, error, ok);
    readStringField(root, "assets_dir", cfg.assetsDir, error, ok);
    readStringField(root, "default_biome", cfg.defaultBiome, error, ok);
    readStringField(root, "default_scene", cfg.defaultScene, error, ok);
    if (!ok) return false;
    if (const JVal *v = root.get("modules")) {
        if (v->type != JVal::Array) {
            if (error) *error = "project.json: 'modules' must be an array of module names";
            return false;
        }
        cfg.hasModuleList = true;
        cfg.modules.clear();
        for (const JVal &m : v->arr) {
            if (m.type != JVal::String || m.str.empty()) {
                if (error) *error = "project.json: 'modules' must be an array of module names";
                return false;
            }
            cfg.modules.push_back(m.str);
        }
    }
    if (const JVal *v = root.get("version")) {
        if (v->type != JVal::Number) {
            if (error) *error = "project.json: 'version' must be a number";
            return false;
        }
        cfg.version = int(std::llround(v->num));
    }
    out = std::move(cfg);
    return true;
}

bool loadProjectConfig(const std::filesystem::path &projectDir, ProjectConfig &out, std::string *error) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (projectDir.empty() || !fs::is_directory(projectDir, ec)) {
        if (error) *error = "--project: '" + projectDir.string() + "' is not a directory";
        return false;
    }
    fs::path manifest = projectDir / "project.json";
    if (!fs::is_regular_file(manifest, ec)) {
        if (error) *error = "--project: missing manifest '" + manifest.string() + "'";
        return false;
    }
    std::ifstream ifs(manifest, std::ios::binary);
    if (!ifs) {
        if (error) *error = "--project: cannot read '" + manifest.string() + "'";
        return false;
    }
    std::stringstream ss;
    ss << ifs.rdbuf();
    ProjectConfig cfg;
    fs::path abs = fs::absolute(projectDir, ec);
    cfg.projectDir = ec ? projectDir.lexically_normal() : abs.lexically_normal();
    fs::path canon = fs::weakly_canonical(cfg.projectDir, ec);
    if (!ec) cfg.projectDir = canon;
    if (!parseProjectConfigJson(ss.str(), cfg, error)) {
        if (error && error->rfind(manifest.string(), 0) != 0) *error = manifest.string() + ": " + *error;
        return false;
    }
    out = std::move(cfg);
    return true;
}

std::vector<std::filesystem::path> listProjectBiomes(const ProjectConfig &cfg) {
    namespace fs = std::filesystem;
    std::vector<fs::path> out;
    std::error_code ec;
    const fs::path dir = cfg.biomesPath();
    if (!fs::is_directory(dir, ec))
        return out;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code fec;
        if (!it->is_regular_file(fec))
            continue;
        std::string ext = it->path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (ext == ".json")
            out.push_back(it->path().lexically_normal());
    }
    std::sort(out.begin(), out.end(), [](const fs::path &a, const fs::path &b) {
        return a.filename().string() < b.filename().string();
    });
    return out;
}

} // namespace engine::core

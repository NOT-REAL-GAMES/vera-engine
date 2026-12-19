#include "core/asset_import.hpp"
#include "core/json.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <system_error>

#ifdef _WIN32
#define ENGINE_POPEN _popen
#define ENGINE_PCLOSE _pclose
#else
#define ENGINE_POPEN popen
#define ENGINE_PCLOSE pclose
#endif

#ifndef VERA_ENGINE_VERA_SRC_DIR
#define VERA_ENGINE_VERA_SRC_DIR ""
#endif
#ifndef VERA_ENGINE_TOOLS_DIR
#define VERA_ENGINE_TOOLS_DIR ""
#endif

namespace engine::core {
namespace {

namespace fs = std::filesystem;

std::string lowerExt(const fs::path &file) {
    std::string e = file.extension().string();
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return e;
}

// Quote one argument for the shell.
std::string shellQuote(const std::string &s) {
#ifdef _WIN32
    return "\"" + s + "\"";
#else
    std::string out = "'";
    for (char c : s) {
        if (c == '\'')
            out += "'\\''";
        else
            out += c;
    }
    return out + "'";
#endif
}

// Runs a command, returning its exit status and combined output.
int runCommand(const std::string &command, std::string &output) {
    FILE *pipe = ENGINE_POPEN((command + " 2>&1").c_str(), "r");
    if (!pipe) {
        output = "could not start: " + command;
        return -1;
    }
    std::array<char, 4096> buf{};
    size_t n = 0;
    while ((n = std::fread(buf.data(), 1, buf.size(), pipe)) > 0)
        output.append(buf.data(), n);
    return ENGINE_PCLOSE(pipe);
}

// The Vera source tree holding tools/assets.py: $VERA_SRC_DIR, else the one this
// engine was built against.
fs::path veraSourceDir() {
    if (const char *env = std::getenv("VERA_SRC_DIR"); env && *env)
        return env;
    return VERA_ENGINE_VERA_SRC_DIR;
}

// A Python that can run the converter: $VERA_PYTHON, a virtual environment kept with
// Vera, else python3. The first one that has numpy wins.
std::string findPython(const fs::path &veraDir) {
    std::vector<std::string> candidates;
    if (const char *env = std::getenv("VERA_PYTHON"); env && *env)
        candidates.emplace_back(env);
    for (const char *rel : {".venv/bin/python", ".deps/assets-venv/bin/python", "build/.venv/bin/python",
                            ".venv/Scripts/python.exe"}) {
        std::error_code ec;
        if (fs::exists(veraDir / rel, ec))
            candidates.push_back((veraDir / rel).string());
    }
    candidates.emplace_back("python3");
    candidates.emplace_back("python");
    for (const std::string &py : candidates) {
        std::string out;
        if (runCommand(shellQuote(py) + " -c " + shellQuote("import numpy"), out) == 0)
            return py;
    }
    return {};
}

} // namespace

bool isScenePack(const fs::path &file) {
    return lowerExt(file) == ".vera";
}

bool isImportableAsset(const fs::path &file) {
    const std::string e = lowerExt(file);
    for (const char *ok : {".vera", ".gltf", ".glb", ".usd", ".usda", ".usdc", ".usdz", ".mtlx"})
        if (e == ok)
            return true;
    return false;
}

AssetImportResult importAsset(const fs::path &sourceIn, const fs::path &destDir, std::string name) {
    AssetImportResult r;
    std::error_code ec;
    const fs::path source = fs::absolute(sourceIn, ec);
    if (ec || !fs::is_regular_file(source, ec)) {
        r.log = "file not found: " + sourceIn.string();
        return r;
    }
    if (!isImportableAsset(source)) {
        r.log = "unsupported file type '" + source.extension().string() +
                "'. Supported: .vera, .gltf, .glb, .usd, .usda, .usdc, .usdz, .mtlx";
        return r;
    }
    if (name.empty())
        name = source.stem().string();
    fs::create_directories(destDir, ec);
    if (ec) {
        r.log = "could not create " + destDir.string() + ": " + ec.message();
        return r;
    }
    const fs::path output = fs::absolute(destDir / (name + ".vera"), ec);

    if (isScenePack(source)) {
        if (fs::equivalent(source, output, ec)) {
            r.ok = true;
            r.output = output;
            r.log = "already in place";
            return r;
        }
        fs::copy_file(source, output, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            r.log = "could not copy to " + output.string() + ": " + ec.message();
            return r;
        }
        r.ok = true;
        r.output = output;
        r.log = "copied " + source.filename().string();
        return r;
    }

    const fs::path veraDir = veraSourceDir();
    if (veraDir.empty() || !fs::exists(veraDir / "tools" / "assets.py", ec)) {
        r.log = "Vera's asset converter (tools/assets.py) was not found. Set VERA_SRC_DIR to the Vera source tree.";
        return r;
    }
    const std::string python = findPython(veraDir);
    if (python.empty()) {
        r.log = "no Python with the converter's packages was found. Install the packages in " +
                (veraDir / "tools" / "asset-requirements.txt").string() + ", or set VERA_PYTHON.";
        return r;
    }
    // The converter reads Vera's material layout relative to its source tree, so it
    // runs from there. It writes to a temporary file and renames it when done.
#ifdef _WIN32
    const std::string cd = "cd /d " + shellQuote(veraDir.string());
#else
    const std::string cd = "cd " + shellQuote(veraDir.string());
#endif
    const std::string command = cd + " && " + shellQuote(python) + " tools/assets.py convert " +
                                shellQuote(source.string()) + " " + shellQuote(output.string());
    const int rc = runCommand(command, r.log);
    r.ok = rc == 0 && fs::is_regular_file(output, ec);
    if (r.ok)
        r.output = output;
    else if (r.log.empty())
        r.log = "the converter failed without output";
    return r;
}

bool isModelSource(const fs::path &file) {
    return isImportableAsset(file) && !isScenePack(file);
}

namespace {

std::vector<fs::path> listFiles(const fs::path &dir, bool (*want)(const fs::path &)) {
    std::vector<fs::path> out;
    std::error_code ec;
    if (!fs::is_directory(dir, ec))
        return out;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec) && want(it->path()))
            out.push_back(it->path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

// The engine's own tools folder (compose_scene.py): $VERA_ENGINE_TOOLS_DIR, else the
// source tree this engine was built from.
fs::path engineToolsDir() {
    if (const char *env = std::getenv("VERA_ENGINE_TOOLS_DIR"); env && *env)
        return env;
    return VERA_ENGINE_TOOLS_DIR;
}

bool isPlainRelativeUri(const std::string &uri) {
    return !uri.empty() && uri.rfind("data:", 0) != 0 && uri.find("://") == std::string::npos &&
           !fs::path(uri).is_absolute() && uri.find("..") == std::string::npos;
}

} // namespace

std::vector<fs::path> listModelSources(const fs::path &dir) {
    return listFiles(dir, &isModelSource);
}

AssetImportResult keepModelSource(const fs::path &sourceIn, const fs::path &destDir) {
    AssetImportResult r;
    std::error_code ec;
    const fs::path source = fs::absolute(sourceIn, ec);
    if (ec || !fs::is_regular_file(source, ec)) {
        r.log = "file not found: " + sourceIn.string();
        return r;
    }
    if (!isModelSource(source)) {
        r.log = "'" + source.filename().string() + "' is not a model file (.gltf, .glb, .usd, .usda, .usdc, .usdz, .mtlx)";
        return r;
    }
    // Already somewhere under destDir: use it in place.
    const fs::path destAbs = fs::weakly_canonical(fs::absolute(destDir, ec), ec);
    const fs::path srcCanon = fs::weakly_canonical(source, ec);
    const fs::path rel = srcCanon.lexically_relative(destAbs);
    if (!rel.empty() && rel.native()[0] != '.') {
        r.ok = true;
        r.output = srcCanon;
        r.log = "already in the project";
        return r;
    }
    fs::create_directories(destDir, ec);
    if (ec) {
        r.log = "could not create " + destDir.string() + ": " + ec.message();
        return r;
    }
    const fs::path output = destAbs / source.filename();
    fs::copy_file(source, output, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        r.log = "could not copy to " + output.string() + ": " + ec.message();
        return r;
    }
    int extra = 0;
    if (lowerExt(source) == ".gltf") {
        // A .gltf keeps its buffers and images in separate files next to it.
        std::ifstream ifs(source, std::ios::binary);
        std::stringstream ss;
        ss << ifs.rdbuf();
        json::Value doc;
        std::string err;
        if (json::parse(ss.str(), doc, &err) && doc.type == json::Value::Object) {
            for (const char *list : {"buffers", "images"}) {
                const json::Value *items = doc.get(list);
                if (!items || items->type != json::Value::Array)
                    continue;
                for (const json::Value &item : items->arr) {
                    const json::Value *uri = item.type == json::Value::Object ? item.get("uri") : nullptr;
                    if (!uri || uri->type != json::Value::String || !isPlainRelativeUri(uri->str))
                        continue;
                    const fs::path from = source.parent_path() / uri->str;
                    const fs::path to = destAbs / uri->str;
                    fs::create_directories(to.parent_path(), ec);
                    fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
                    if (ec) {
                        r.log = "could not copy '" + uri->str + "' used by " + source.filename().string() + ": " + ec.message();
                        return r;
                    }
                    ++extra;
                }
            }
        }
    }
    r.ok = true;
    r.output = output;
    r.log = "copied " + source.filename().string() + (extra ? " and " + std::to_string(extra) + " file(s) it uses" : "");
    return r;
}

ComposeResult composeScene(const std::vector<ComposeModel> &models, const fs::path &outputIn) {
    ComposeResult r;
    std::error_code ec;
    if (models.empty()) {
        r.log = "no models to build a scene from";
        return r;
    }
    const fs::path veraDir = veraSourceDir();
    if (veraDir.empty() || !fs::exists(veraDir / "tools" / "asset_import.py", ec)) {
        r.log = "Vera's asset importer (tools/asset_import.py) was not found. Set VERA_SRC_DIR to the Vera source tree.";
        return r;
    }
    const fs::path script = engineToolsDir() / "compose_scene.py";
    if (!fs::exists(script, ec)) {
        r.log = "the scene builder (compose_scene.py) was not found. Set VERA_ENGINE_TOOLS_DIR to the engine's tools folder.";
        return r;
    }
    const std::string python = findPython(veraDir);
    if (python.empty()) {
        r.log = "no Python with the converter's packages was found. Install the packages in " +
                (veraDir / "tools" / "asset-requirements.txt").string() + ", or set VERA_PYTHON.";
        return r;
    }
    const fs::path output = fs::absolute(outputIn, ec);
    fs::create_directories(output.parent_path(), ec);
    const fs::path jobFile = output.string() + ".job.json";
    const fs::path resultFile = output.string() + ".result.json";
    fs::remove(resultFile, ec);
    {
        std::ostringstream os;
        os << "{\"vera_tools\": " << json::quote((veraDir / "tools").string()) << ", \"output\": "
           << json::quote(output.string()) << ", \"result\": " << json::quote(resultFile.string()) << ", \"models\": [";
        for (size_t i = 0; i < models.size(); ++i) {
            os << (i ? ", " : "") << "{\"source\": " << json::quote(fs::absolute(models[i].source, ec).string())
               << ", \"matrix\": [";
            for (size_t k = 0; k < 16; ++k) {
                char buf[40];
                const auto res = std::to_chars(buf, buf + sizeof(buf), models[i].matrix[k]);
                os << (k ? ", " : "") << std::string(buf, res.ptr);
            }
            os << "]}";
        }
        os << "]}\n";
        std::ofstream ofs(jobFile, std::ios::binary);
        ofs << os.str();
        if (!ofs) {
            r.log = "cannot write " + jobFile.string();
            return r;
        }
    }
    // Vera's importer reads its material layout relative to the Vera source tree.
#ifdef _WIN32
    const std::string cd = "cd /d " + shellQuote(veraDir.string());
#else
    const std::string cd = "cd " + shellQuote(veraDir.string());
#endif
    const int rc = runCommand(cd + " && " + shellQuote(python) + " " + shellQuote(script.string()) + " " +
                                  shellQuote(jobFile.string()),
                              r.log);
    fs::remove(jobFile, ec);
    if (rc != 0 || !fs::is_regular_file(output, ec)) {
        if (r.log.empty())
            r.log = "the scene builder failed without output";
        return r;
    }
    std::ifstream ifs(resultFile, std::ios::binary);
    std::stringstream ss;
    ss << ifs.rdbuf();
    ifs.close();
    fs::remove(resultFile, ec);
    json::Value doc;
    std::string err;
    const json::Value *list = json::parse(ss.str(), doc, &err) ? doc.get("models") : nullptr;
    if (!list || list->type != json::Value::Array || list->arr.size() != models.size()) {
        r.log += "\nthe scene builder's result could not be read";
        return r;
    }
    for (const json::Value &m : list->arr) {
        auto num = [&](const char *key) {
            const json::Value *v = m.type == json::Value::Object ? m.get(key) : nullptr;
            return v && v->type == json::Value::Number ? int(v->num) : 0;
        };
        r.models.push_back({num("tiles"), num("actors"), num("first_actor")});
    }
    r.ok = true;
    return r;
}

std::vector<fs::path> listScenePacks(const fs::path &dir) {
    return listFiles(dir, &isScenePack);
}

} // namespace engine::core

#include "core/asset_import.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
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

std::vector<fs::path> listScenePacks(const fs::path &dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    if (!fs::is_directory(dir, ec))
        return out;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec) && isScenePack(it->path()))
            out.push_back(it->path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace engine::core

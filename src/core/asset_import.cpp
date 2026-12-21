#include "core/asset_import.hpp"
#include "core/json.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <future>
#include <iterator>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#define ENGINE_POPEN _popen
#define ENGINE_PCLOSE _pclose
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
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
// Vera, else a system interpreter. Only legacy synchronous calls probe numpy.
std::vector<std::string> pythonCandidates(const fs::path &veraDir) {
    std::vector<std::string> candidates;
    if (const char *env = std::getenv("VERA_PYTHON"); env && *env)
        candidates.emplace_back(env);
    for (const char *rel : {".venv/bin/python", ".deps/assets-venv/bin/python", "build/.venv/bin/python",
                            ".venv/Scripts/python.exe"}) {
        std::error_code ec;
        if (fs::exists(veraDir / rel, ec))
            candidates.push_back((veraDir / rel).string());
    }
#ifdef _WIN32
    candidates.emplace_back("python");
    candidates.emplace_back("python3");
#else
    candidates.emplace_back("python3");
    candidates.emplace_back("python");
#endif
    return candidates;
}

std::string findPython(const fs::path &veraDir) {
    const auto candidates = pythonCandidates(veraDir);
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
        const auto &path = it->path();
        if (it->is_directory(ec)) {
            std::error_code ignored;
            if (it->is_symlink(ignored))
                continue;
            if (fs::exists(path / ".vera-pending", ignored)) {
                it.disable_recursion_pending();
                continue;
            }
            // An accepted import exposes one pack and (if retained here) its
            // model. Dependencies such as USD sublayers are not separate assets.
            if (fs::is_regular_file(path / ".vera-import", ignored)) {
                it.disable_recursion_pending();
                const auto pack = path / "final.vera";
                if (want(pack) && fs::is_regular_file(pack, ignored))
                    out.push_back(pack);
                std::ifstream marker(path / ".vera-import", std::ios::binary);
                std::array<char, 4096> filename{};
                marker.read(filename.data(), filename.size());
                if (marker.gcount() == std::streamsize(filename.size()))
                    continue;
                const fs::path name = std::string(filename.data(), size_t(marker.gcount()));
                const auto model = path / "source" / name;
                if (name == name.filename() && isModelSource(name) && want(model) && fs::is_regular_file(model, ignored))
                    out.push_back(model);
            }
        } else if (it->is_regular_file(ec) && want(path)) {
            out.push_back(path);
        }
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

namespace {

using namespace std::chrono_literals;

// Launch the interpreter directly. Shell quoting is insufficient for arbitrary
// filenames, and closing a pipe would not terminate a long-running conversion.
template <typename Poll>
bool runConverter(std::vector<std::string> arguments, const fs::path &log, Poll poll) {
#ifdef _WIN32
    std::wstring command;
    for (const auto &arg : arguments) {
        // Windows paths cannot contain quotes. Double any trailing backslashes
        // before closing the quoted argument (CommandLineToArgvW convention).
        const auto value = fs::path(arg).wstring();
        if (value.find(L'"') != std::wstring::npos)
            throw std::runtime_error("Invalid converter argument");
        if (!command.empty())
            command += L' ';
        command += L'"' + value;
        for (auto i = value.rbegin(); i != value.rend() && *i == L'\\'; ++i)
            command += L'\\';
        command += L'"';
    }
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE file = CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &security, CREATE_NEW, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        throw std::runtime_error("Could not create converter log");
    STARTUPINFOW start{};
    start.cb = sizeof(start);
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdOutput = start.hStdError = file;
    PROCESS_INFORMATION process{};
    BOOL launched = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr,
                                   &start, &process);
    CloseHandle(file);
    if (!launched)
        throw std::runtime_error("Could not launch Vera's converter. Check VERA_PYTHON.");
    CloseHandle(process.hThread);
    while (WaitForSingleObject(process.hProcess, 20) == WAIT_TIMEOUT) {
        if (!poll()) {
            TerminateProcess(process.hProcess, 1);
            WaitForSingleObject(process.hProcess, INFINITE);
            break;
        }
    }
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hProcess);
    return code == 0;
#else
    std::vector<char *> args;
    for (auto &arg : arguments)
        args.push_back(arg.data());
    args.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    int err = posix_spawn_file_actions_init(&actions);
    if (err)
        throw std::system_error(err, std::generic_category(), "Converter launch failed");
    err = posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, log.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600);
    if (!err)
        err = posix_spawn_file_actions_adddup2(&actions, STDOUT_FILENO, STDERR_FILENO);
    pid_t pid{};
    if (!err)
        err = posix_spawnp(&pid, args.front(), &actions, nullptr, args.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (err)
        throw std::system_error(err, std::generic_category(), "Could not run converter. Check VERA_PYTHON");
    int status{};
    for (;;) {
        const auto result = waitpid(pid, &status, WNOHANG);
        if (result == pid)
            return WIFEXITED(status) && WEXITSTATUS(status) == 0;
        if (result < 0 && errno != EINTR)
            throw std::system_error(errno, std::generic_category(), "Converter wait failed");
        if (!poll()) {
            kill(pid, SIGKILL);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
            return false;
        }
        std::this_thread::sleep_for(20ms);
    }
#endif
}

fs::path reserveDirectory(const fs::path &root, const fs::path &source) {
    fs::create_directories(root);
    if (fs::is_symlink(root))
        throw fs::filesystem_error("Refusing a redirected import folder", root, std::make_error_code(std::errc::invalid_argument));
    static std::atomic_uint64_t serial{};
    const auto time = std::chrono::steady_clock::now().time_since_epoch().count();
    for (;;) {
        auto path = root / (source.stem().string() + "-" + std::to_string(time) + "-" + std::to_string(serial++));
        // An attempt can include an unpublished copy of local dependencies.
        // Reserve an isolated path atomically, including in the shared temp dir.
#ifdef _WIN32
        if (fs::create_directory(path))
            return path;
#else
        if (::mkdir(path.c_str(), 0700) == 0)
            return path;
        if (errno != EEXIST)
            throw fs::filesystem_error("Could not reserve import folder", path, {errno, std::generic_category()});
#endif
    }
}

// Editor destruction must not wait on I/O or a converter. Keep futures until
// their children are reaped, and join any last cleanups on process shutdown.
void launchImport(auto function) {
    static std::mutex lock;
    static std::vector<std::future<void>> tasks;
    const std::lock_guard guard(lock);
    std::erase_if(tasks, [](auto &task) { return task.wait_for(0s) == std::future_status::ready; });
    tasks.push_back(std::async(std::launch::async, std::move(function)));
}

} // namespace

struct AssetImportJob::State {
    std::mutex mutex;
    std::condition_variable done;
    AssetImportProgress result;
    std::atomic_bool cancelled{};
    bool accepted = false;

    void run(const fs::path &input, const fs::path &project, bool libraryOnly) {
        fs::path dir;
        std::error_code ignored;
        try {
            if (cancelled)
                return;
            if (!isImportableAsset(input) || !fs::is_regular_file(input))
                throw std::runtime_error("Missing or unsupported asset: " + input.string());
            const auto source = fs::canonical(input);
            const auto vera = veraSourceDir();
            const auto script = vera / "tools" / "asset_progressive.py";
            if (vera.empty() || !fs::is_regular_file(script))
                throw std::runtime_error("Missing tools/asset_progressive.py. Check VERA_SRC_DIR.");
            bool copy = false;
            if (!project.empty()) {
                auto root = fs::weakly_canonical(fs::absolute(project));
                const auto rel = source.lexically_relative(root);
                copy = rel.empty() || *rel.begin() == "..";
                dir = reserveDirectory(root / "imports", source);
            } else {
                try {
                    dir = reserveDirectory(source.parent_path() / ".vera-cache", source);
                } catch (const fs::filesystem_error &) {
                    dir = reserveDirectory(fs::temp_directory_path() / "vera-cache", source);
                }
            }
            if (!std::ofstream(dir / ".vera-pending"))
                throw std::runtime_error("Could not mark staging directory");
            {
                std::ofstream marker(dir / ".vera-import", std::ios::binary);
                if (copy && isModelSource(source))
                    marker << source.filename().string();
                marker.close();
                if (!marker)
                    throw std::runtime_error("Could not write import metadata");
                const std::lock_guard guard(mutex);
                if (!cancelled) {
                    result.source = copy ? dir / "source" / source.filename() : source;
                    result.stage = libraryOnly ? "Building pack" : "Preparing preview";
                }
            }

            // Do the dependency check in the cancellable child itself.
            const auto python = pythonCandidates(vera).front();
            auto poll = [&] {
                if (cancelled)
                    return false;
                if (!libraryOnly) {
                    const bool preview = fs::is_regular_file(dir / "preview.vera", ignored);
                    const bool detail = fs::is_regular_file(dir / "detail.vera", ignored);
                    const std::lock_guard guard(mutex);
                    if (cancelled)
                        return false;
                    if (preview && result.preview.empty()) {
                        result.preview = dir / "preview.vera";
                        result.stage = "Refining geometry";
                    }
                    if (detail && result.detail.empty()) {
                        result.detail = dir / "detail.vera";
                        result.stage = "Packing final detail";
                    }
                }
                return true;
            };
            std::vector<std::string> args{python, "-B", script.string(), source.string(), dir.string()};
            if (copy)
                args.emplace_back("--keep-source");
            if (libraryOnly)
                args.emplace_back("--library-only");
            const auto log = dir / "import.log";
            if (poll()) {
                const bool ok = runConverter(std::move(args), log, poll);
                if (poll()) {
                    std::ifstream inputLog(log, std::ios::binary | std::ios::ate);
                    if (inputLog)
                        inputLog.seekg(std::max<std::streamoff>(0, std::streamoff(inputLog.tellg()) - 8192));
                    std::string message{std::istreambuf_iterator<char>(inputLog), {}};
                    inputLog.close();
                    if (!ok || !fs::is_regular_file(dir / "final.vera") ||
                        (!libraryOnly && (!fs::is_regular_file(dir / "preview.vera") ||
                                          !fs::is_regular_file(dir / "detail.vera"))))
                        throw std::runtime_error(message.empty() ? "Converter did not finish the pack" : message);
                    std::unique_lock lock(mutex);
                    if (!cancelled) {
                        result.log = std::move(message);
                        result.finalPack = dir / "final.vera";
                        result.complete = true;
                        result.stage = "Ready";
                        done.wait(lock, [&] { return cancelled || accepted; });
                    }
                    if (accepted) {
                        lock.unlock();
                        fs::remove(log, ignored);
                        fs::remove(dir / "preview.vera", ignored);
                        fs::remove(dir / "detail.vera", ignored);
                        return;
                    }
                }
            }
        } catch (const std::exception &error) {
            const std::lock_guard guard(mutex);
            if (!cancelled) {
                result = {};
                result.failed = true;
                result.stage = "Import failed";
                result.log = error.what();
            }
        }
        if (!dir.empty())
            fs::remove_all(dir, ignored);
    }
};

AssetImportJob::AssetImportJob(fs::path source, fs::path projectAssets, bool libraryOnly)
    : state_(std::make_shared<State>()) {
    state_->result.stage = "Staging";
    launchImport([state = state_, source = std::move(source), project = std::move(projectAssets), libraryOnly] {
        state->run(source, project, libraryOnly);
    });
}

AssetImportJob::~AssetImportJob() {
    cancel();
}

AssetImportProgress AssetImportJob::progress() const {
    const std::lock_guard guard(state_->mutex);
    return state_->result;
}

void AssetImportJob::cancel() noexcept {
    const std::lock_guard guard(state_->mutex);
    if (state_->accepted || state_->result.failed || state_->cancelled)
        return;
    state_->cancelled = true;
    state_->result = {};
    state_->result.cancelled = true;
    state_->result.stage = "Cancelled";
    state_->done.notify_one();
}

void AssetImportJob::accept() noexcept {
    const std::lock_guard guard(state_->mutex);
    if (!state_->result.complete || state_->accepted)
        return;
    state_->accepted = true;
    std::error_code ignored;
    fs::remove(state_->result.finalPack.parent_path() / ".vera-pending", ignored);
    state_->done.notify_one();
}

} // namespace engine::core

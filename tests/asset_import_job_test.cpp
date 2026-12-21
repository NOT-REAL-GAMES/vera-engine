#include "core/asset_import.hpp"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace engine::core;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace {
void require(bool ok, const std::string &message) {
    if (!ok)
        throw std::runtime_error(message);
}

template <class Predicate>
void await(Predicate predicate) {
    const auto deadline = std::chrono::steady_clock::now() + 30s;
    while (!predicate()) {
        require(std::chrono::steady_clock::now() < deadline, "Import timed out");
        std::this_thread::sleep_for(10ms);
    }
}

AssetImportProgress finish(AssetImportJob &job) {
    AssetImportProgress p;
    await([&] {
        p = job.progress();
        return p.failed || p.cancelled || p.complete;
    });
    require(p.complete && !p.failed && !p.cancelled && fs::is_regular_file(p.finalPack), p.log);
    return p;
}

void exercise(const fs::path &root) {
    const auto source = root / "reader's sample.gltf";
    const auto project = root / "assets";
    std::ofstream(source) << R"({
        "asset":{"version":"2.0"},"buffers":[{"uri":"triangle.bin","byteLength":36}],
        "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
        "nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0
    })";
    const float points[]{0,0,0, 1,0,0, 0,1,0};
    std::ofstream(root / "triangle.bin", std::ios::binary).write(reinterpret_cast<const char *>(points), sizeof(points));

    AssetImportJob first(source, project);
    auto a = finish(first);
    require(fs::is_regular_file(a.preview) && fs::is_regular_file(a.detail), "Missing revisions");
    require(a.source != source && fs::is_regular_file(a.source.parent_path() / "triangle.bin"), "Missing dependency");
    require(listScenePacks(project).empty() && listModelSources(project).empty(), "Unaccepted data in library");
    first.accept();
    std::ofstream(a.source.parent_path() / "sublayer.usda") << "#usda 1.0";
    require(listScenePacks(project) == std::vector<fs::path>{a.finalPack}, "Published unexpected packs");
    require(listModelSources(project) == std::vector<fs::path>{a.source}, "Missing project source");

    AssetImportJob another(source, project, true);
    auto b = finish(another);
    require(b.preview.empty() && b.detail.empty(), "Library-only import built intermediate packs");
    require(b.source != a.source && b.finalPack != a.finalPack, "Reimport overwrote previous version");
    another.cancel(); // Conversion finished but the renderer has not accepted it.
    await([&] { return !fs::exists(b.finalPack.parent_path()); });
    require(another.progress().cancelled && !another.progress().complete, "Cancelled job completed");

    AssetImportJob packed(a.finalPack, project);
    auto c = finish(packed);
    require(c.source == a.finalPack && c.finalPack != a.finalPack, "Existing project pack was overwritten");
    packed.accept();
    require(listScenePacks(project).size() == 2, "Wrong number of accepted versions");

    AssetImportJob cancelled(source, project);
    cancelled.cancel();
    require(cancelled.progress().cancelled, "Immediate cancellation failed");
#ifndef _WIN32
    fs::create_directory(root / "redirected");
    fs::create_directory_symlink(project, root / "redirected" / "imports");
    AssetImportJob redirected(source, root / "redirected");
    await([&] { return redirected.progress().failed; });
    require(listScenePacks(project).size() == 2, "Redirected staging folder changed another project");
#endif
    AssetImportJob invalid(root / "missing.gltf", project);
    await([&] { return invalid.progress().failed; });
    require(!invalid.progress().log.empty(), "Missing error message");
    require(fs::is_regular_file(source) && fs::is_regular_file(a.finalPack), "Original or accepted data lost");
    await([&] { return !fs::exists(a.preview) && !fs::exists(c.detail); });
}
// Slow, deterministic test converter. A waiting child must actually be
// stopped and reaped for its directory to disappear. A second attempt with
// the same source must retain its files throughout.
void cancelDuringConversion(const fs::path &root) {
    fs::create_directories(root / "tools");
    std::ofstream(root / "tools" / "asset_progressive.py") << R"(
import sys, time
from pathlib import Path
dest = Path(sys.argv[2])
(dest / 'preview.vera').write_bytes(b'preview')
time.sleep(60)
(dest / 'final.vera').write_bytes(b'late')
)";
#ifdef _WIN32
    _putenv_s("VERA_SRC_DIR", root.string().c_str());
#else
    setenv("VERA_SRC_DIR", root.string().c_str(), 1);
#endif
    const auto source = root / "reader's sample.gltf";
    auto preview = [](AssetImportJob &job) {
        AssetImportProgress p;
        await([&] {
            p = job.progress();
            return !p.preview.empty() || p.failed;
        });
        require(!p.failed && !p.complete, p.log);
        return p.preview;
    };
    fs::path b;
    {
        AssetImportJob first(source);
        AssetImportJob second(source);
        const auto a = preview(first);
        b = preview(second);
        require(a != b, "Two attempts share staging space");
        first.cancel();
        await([&] { return !fs::exists(a.parent_path()); });
        require(first.progress().cancelled && first.progress().preview.empty(), "Cancelled revision is visible");
        require(fs::is_regular_file(b), "Cancelling one attempt erased another's preview");
    }
    await([&] { return !fs::exists(b.parent_path()); });
    require(fs::is_regular_file(source), "Abandoned conversion removed the original source");
}
} // namespace

int main() {
    const auto id = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto root = fs::temp_directory_path() / ("vera-import-" + id);
    if (!fs::create_directory(root))
        return 1;
    int status{};
    try {
        exercise(root);
        cancelDuringConversion(root);
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        status = 1;
    }
    fs::remove_all(root);
    return status;
}

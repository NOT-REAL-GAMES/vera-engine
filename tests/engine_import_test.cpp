#include "modules/objects/objects_module.hpp"
#include "core/empty_scene.hpp"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <thread>
#include <set>

using namespace engine::core;
using namespace engine::objects;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {
void require(bool ok, const std::string &message) {
    if (!ok) throw std::runtime_error(message);
}

// A local glTF with a separate buffer also exercises project-relative source
// preservation. The two triangles are visible above the voxel terrain.
void run(const fs::path &root) {
    const auto source = root / "cabin.gltf";
    std::ofstream(source) << R"({
        "asset":{"version":"2.0"},"buffers":[{"uri":"cabin.bin","byteLength":72}],
        "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":72}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":6,"type":"VEC3"}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
        "nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0
    })";
    const float points[]{-1,0,0, 1,0,0, 1,2,0, -1,0,0, 1,2,0, -1,2,0};
    std::ofstream(root / "cabin.bin", std::ios::binary).write(reinterpret_cast<const char *>(points), sizeof(points));

    // A second model has both a static component and a morphing part.
    const auto animated = root / "door.gltf";
    std::ofstream(animated) << R"({
        "asset":{"version":"2.0"},"buffers":[{"uri":"cabin.bin","byteLength":72},{"uri":"clock.bin","byteLength":8}],
        "bufferViews":[{"buffer":0,"byteLength":72},{"buffer":1,"byteLength":8}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":6,"type":"VEC3"},
                     {"bufferView":1,"componentType":5126,"count":2,"type":"SCALAR","min":[0],"max":[1]}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0}}]},
                  {"weights":[0],"primitives":[{"attributes":{"POSITION":0},"targets":[{"POSITION":0}]}]}],
        "nodes":[{"mesh":0},{"mesh":1,"name":"door","translation":[2,0,0]}],"scenes":[{"nodes":[0,1]}],"scene":0,
        "animations":[{"samplers":[{"input":1,"output":1}],
                       "channels":[{"sampler":0,"target":{"node":1,"path":"weights"}}]}]
    })";
    const float clock[]{0, 1};
    std::ofstream(root / "clock.bin", std::ios::binary).write(reinterpret_cast<const char *>(clock), sizeof(clock));

    AppOptions options;
    options.rt = 0;
    ProjectConfig project;
    project.projectDir = root;
    RendererSetup setup;
    setup.config = vera_default_config();
    auto &cfg = setup.config;
    cfg.width = 192;
    cfg.height = 108;
    RendererSetup fallback;
    require(!supplyEmptyScene(fallback), "unrequested world was created");
    fallback.requiresWorld = true;
    require(supplyEmptyScene(fallback) && fallback.config.scene, "missing empty editor world");
    fallback.config.scene = "voxels:1337";
    require(!supplyEmptyScene(fallback), "existing base was replaced");
    cfg.scene = fallback.config.scene;
    cfg.flags = VERA_DEFERRED | VERA_RESIDENT | VERA_DAYLIGHT | VERA_LIVE_ASSETS;
    if (std::getenv("VERA_TEST_VALIDATE")) cfg.flags |= VERA_VALIDATE;
    ObjectsModule objects;
    objects.chooseScene(options, &project, setup);
    objects.configure(options, &project, setup);
    vera::Renderer renderer(cfg);
    const auto device = renderer.backend().device;
    FlyCamera camera;
    camera.lookAt({0, 512, 5}, {0, 512, 0});
    AppContext ctx{.options = options, .project = &project, .renderer = renderer, .camera = camera};
    ctx.extent = {cfg.width, cfg.height};
    ctx.sceneSpec = cfg.scene;
    ctx.label = "My terrain";
    objects.start(ctx);

    const auto start = Clock::now();
    auto &imports = ctx.imports;
    auto &queue = imports.queue;
    auto &world = objects.world();
    auto &reg = world.registry;
    const auto lamp = world.create("Unsaved lamp");
    reg.emplace<PointLight>(lamp);

    auto frame = [&] {
        auto f = vera_default_frame();
        f.work = VERA_WORLD;
        f.manual_camera = 1;
        f.capture = 1;
        f.seconds = float(ctx.seconds);
        const auto target = camera.target();
        for (int i = 0; i < 3; ++i) {
            f.eye[i] = float(camera.position[i]);
            f.target[i] = float(target[i]);
        }
        objects.prepareFrame(ctx, f);
        auto ticket = renderer.render(f);
        renderer.wait(ticket.value);
        imports.frameSubmitted();
        require(!ctx.sceneChangeRequested && renderer.backend().device == device, "scene reload or device switch");
        std::vector<float> depth(cfg.width * cfg.height);
        std::vector<uint32_t> pixels(depth.size());
        require(vera_read(renderer.get(), ticket.value, pixels.data(), depth.data(), depth.size()), "capture failed");
        return depth;
    };
    auto until = [&](auto done) {
        const auto deadline = Clock::now() + 40s;
        while (!done()) {
            require(Clock::now() < deadline, "timed out waiting for an import");
            ctx.seconds = std::chrono::duration<double>(Clock::now() - start).count();
            imports.tick(ctx);
            frame();
            std::this_thread::sleep_for(2ms);
        }
    };
    auto wait = [&](ImportEntry &job) {
        until([&] { return job.state == ImportState::Done || job.state == ImportState::Failed; });
        require(job.state == ImportState::Done, job.stage + " " + job.log);
    };
    auto preview = [&](ImportEntry &job) {
        until([&] { return job.progress >= .4f || job.state == ImportState::Failed; });
        require(job.state == ImportState::Running, job.stage);
    };

    auto empty = frame();
    require(objects.addMesh(ctx, source, kNoEntity), "queue model");
    auto &add = queue.entries().back();
    preview(add);
    require(reg.view<MeshModel>().empty() && world.toJson().find("cabin") == std::string::npos, "preview was editable");
    reg.get<PointLight>(lamp).intensity = 99;
    imports.cancel(ctx, add);
    require(imports.placements.empty() && reg.get<PointLight>(lamp).intensity == 99, "cancel lost an unrelated edit");
    require(queue.retry(add), "retry failed");
    wait(add);
    require(imports.placements.size() == 1 && world.roots().size() == 2, "wrong number of accepted models");
    const auto cabin = world.roots()[1];
    const auto id = reg.get<MeshModel>(cabin).placement;
    require(id && !fs::path(reg.get<MeshModel>(cabin).pack).is_absolute(), "invalid project placement");
    auto withCabin = frame();
    require(withCabin != empty, "accepted asset did not affect depth");
    reg.get<Transform>(cabin).position.x += 12;
    until([&] { return frame() != withCabin; });
    require(imports.placements.at(id).matrix[3] == 12, "mesh did not move live");
    const auto saved = project.worldsPath() / "objects.json";
    require(world.save(saved), "save failed");
    auto before = world.toJson();
    require(objects.addMesh(ctx, root / "missing.gltf", cabin), "queue replacement");
    auto &bad = queue.entries().back();
    until([&] { return bad.state == ImportState::Failed; });
    require(world.toJson() == before && imports.placements.contains(id), "failed replacement lost committed model");
    objects.removeMesh(ctx, cabin);
    require(imports.placements.empty(), "last mesh removal");
    require(objects.loadFrom(saved, ctx), "reload failed");
    imports.finishHeadless(ctx);
    require(world.toJson() == before && imports.placements.contains(id), "saved placement not restored");
    require(!fs::exists(project.worldsPath() / "scene.vera"), "live meshes triggered composition");

    auto &open = queue.enqueue({.source = imports.placements.at(id).pack, .action = ImportAction::Open});
    auto &door = queue.enqueue({.source = animated});
    imports.tick(ctx);
    camera.position.x = 7;
    const auto oldCamera = camera;
    reg.get<Name>(world.roots()[0]).value = "Edited while loading";
    before = world.toJson();
    preview(open);
    require(imports.openPreview() && ctx.label != "My terrain", "Open alone did not switch at preview");
    camera.position.z += 99;
    imports.cancel(ctx, open);
    require(ctx.label == "My terrain" && camera.position == oldCamera.position &&
            world.toJson() == before && door.held(queue.current()), "open rollback or queue barrier");
    require(queue.retry(open), "retry before failed GPU upload");
    auto previewDeadline = Clock::now() + 40s;
    while (!imports.openPreview()) {
        require(Clock::now() < previewDeadline && open.state != ImportState::Failed, "GPU test preview missing");
        imports.tick(ctx);
        std::this_thread::sleep_for(2ms);
    }
    const auto revisionProgress = open.progress;
    for (int i = 0; i < 10; ++i)
        imports.tick(ctx); // Simulate failed swapchain acquires.
    require(open.progress == revisionProgress, "undrawn revision advanced");
    require(imports.rejectFrame(ctx, "insufficient page memory"), "GPU failure not handled");
    require(open.state == ImportState::Failed && !imports.baseHidden() && world.toJson() == before &&
                camera.position == oldCamera.position && door.held(queue.current()), "GPU rollback lost state");
    frame();
    std::set<fs::path> existing;
    for (const auto &dir : fs::directory_iterator(project.assetsPath() / "imports")) existing.insert(dir.path());
    require(queue.retry(open), "open retry failed");
    preview(open);
    // Simulate a damaged final pack after the first preview has already
    // replaced the scene. The renderer must reject it and restore the old one.
    fs::path damaged;
    const auto deadline = Clock::now() + 10s;
    while (damaged.empty()) {
        require(Clock::now() < deadline, "no staged final pack");
        for (const auto &dir : fs::directory_iterator(project.assetsPath() / "imports")) {
            if (!existing.contains(dir.path()) && fs::exists(dir.path() / ".vera-pending") &&
                fs::is_regular_file(dir.path() / "final.vera"))
                damaged = dir.path() / "final.vera";
        }
        std::this_thread::sleep_for(2ms);
    }
    fs::resize_file(damaged, 8);
    until([&] { return open.state == ImportState::Failed || open.state == ImportState::Done; });
    require(open.state == ImportState::Failed && ctx.label == "My terrain" && camera.position == oldCamera.position &&
            world.toJson() == before && door.held(queue.current()), "damaged revision did not roll back");
    require(queue.retry(open), "retry after rejection failed");
    wait(open);
    require(world.roots().size() == 1 && world.environment.standalone, "previous editor world remained active");
    preview(door);
    require(reg.view<ActorBinding>().empty() && !imports.placements.contains(door.placement),
            "animated preview exposed an editable part");
    wait(door);
    const auto &parts = imports.placements.at(door.placement).parts;
    require(parts.size() == 1 && parts[0].clip == 0 && parts[0].info.target_count == 1, "missing accepted clip");
    const auto child = world.childrenOf(world.roots().back()).at(0);
    auto &part = reg.get<ActorBinding>(child);
    require(part.placement == door.placement && part.actor == 0, "part not linked to its owner");
    part.visible = false;
    reg.get<Transform>(child).position.x = 2.5;
    frame();
    require(!parts[0].visible && parts[0].matrix[3] == 2.5f, "local actor edits not applied");
    require(imports.placements.size() == 2 && world.roots().size() == 2, "dependent import missing or duplicated");
    require(imports.close(ctx), "could not close replacement");
    imports.finishHeadless(ctx);
    require(!imports.baseHidden() && ctx.sceneSpec == cfg.scene && world.toJson() == before &&
            imports.placements.contains(id), "close did not restore the editor and mixed scene");
    require(!vera_validation_errors(renderer.get()), "Vulkan validation errors");
    imports.stop(ctx);
    objects.stop(ctx);
}
}

int main() {
    const auto root = fs::temp_directory_path() / ("vera-engine-import-" + std::to_string(Clock::now().time_since_epoch().count()));
    try {
        require(fs::create_directory(root), "test directory creation failed");
        run(root);
        fs::remove_all(root);
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "engine-import-test: %s\n", e.what());
        std::error_code ec;
        fs::remove_all(root, ec);
        return 1;
    }
}

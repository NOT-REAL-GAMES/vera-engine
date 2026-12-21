#include "core/fly_camera.hpp"
#include "objects/object_world.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>
#include <cstdio>
#include <stdexcept>

using namespace engine::objects;

namespace {
void require(bool ok, const char *what) {
    if (!ok)
        throw std::runtime_error(what);
}
bool near(const glm::dvec3 &a, const glm::dvec3 &b, double eps = 1e-4) { return glm::length(a - b) < eps; }
glm::dvec3 worldPos(const ObjectWorld &w, Entity e) { return glm::dvec3(w.worldMatrix(e)[3]); }
} // namespace

int main() {
    try {
        {
            // Fly camera: the wheel scales speed exponentially and stays within its limits.
            engine::core::FlyCamera cam;
            const double base = cam.speed;
            cam.adjustSpeed(3.0);
            require(std::abs(cam.speed - base * std::pow(engine::core::FlyCamera::kSpeedStep, 3.0)) < 1e-9, "speed up");
            cam.adjustSpeed(-3.0);
            require(std::abs(cam.speed - base) < 1e-9, "speed back down");
            cam.adjustSpeed(1000.0);
            require(cam.speed == engine::core::FlyCamera::kMaxSpeed, "speed upper limit");
            cam.adjustSpeed(-1000.0);
            require(cam.speed == engine::core::FlyCamera::kMinSpeed, "speed lower limit");
            cam.speed = 2.0;
            cam.position = {};
            engine::core::FlyCamera::MoveInput in;
            in.forward = true;
            cam.move(in, 0.5);
            require(std::abs(cam.position.z + 1.0) < 1e-9, "moves speed * dt");
            in.fast = true;
            cam.move(in, 0.5);
            require(std::abs(cam.position.z + 1.0 + cam.fastMultiplier) < 1e-9, "fast multiplies speed");
        }
        ObjectWorld w;
        const Entity root = w.create("Root");
        const Entity child = w.create("Child", root);
        const Entity leaf = w.create("Leaf", child);
        require(w.roots().size() == 1 && w.childrenOf(root).size() == 1 && w.parentOf(leaf) == child, "hierarchy links");

        // Parent transforms carry down the chain: rotate the root a quarter turn about Y.
        w.registry.get<Transform>(root).position = {10.0, 0.0, 0.0};
        w.registry.get<Transform>(root).rotation = glm::angleAxis(glm::half_pi<float>(), glm::vec3(0, 1, 0));
        w.registry.get<Transform>(child).position = {0.0, 0.0, -2.0};
        w.registry.get<Transform>(leaf).position = {1.0, 0.0, 0.0};
        require(near(worldPos(w, child), {8.0, 0.0, 0.0}), "child world position");
        require(near(worldPos(w, leaf), {8.0, 0.0, -1.0}), "leaf world position");
        w.updateWorldTransforms();
        require(near(glm::dvec3(w.registry.get<WorldTransform>(leaf).matrix[3]), {8.0, 0.0, -1.0}), "cached world transform");

        // Reparenting keeps the object where it is in the world, and refuses cycles.
        require(!w.setParent(root, leaf), "an object must not become its own descendant");
        require(w.setParent(leaf, kNoEntity), "reparent to root");
        require(w.roots().size() == 2 && w.childrenOf(child).empty(), "reparent relinks");
        require(near(worldPos(w, leaf), {8.0, 0.0, -1.0}), "reparent keeps world position");
        require(w.setParent(leaf, root) && near(worldPos(w, leaf), {8.0, 0.0, -1.0}), "reparent under rotated parent");

        // setWorldMatrix solves for the local transform, including scale.
        w.registry.get<Transform>(root).scale = {2.0f, 2.0f, 2.0f};
        w.setWorldMatrix(child, glm::translate(glm::dmat4(1.0), glm::dvec3(1.0, 2.0, 3.0)));
        require(near(worldPos(w, child), {1.0, 2.0, 3.0}), "setWorldMatrix position");
        require(std::abs(w.registry.get<Transform>(child).scale.x - 0.5f) < 1e-4f, "setWorldMatrix compensates parent scale");

        // Save and load round trip with components.
        w.registry.emplace<PointLight>(leaf, glm::vec3(1.0f, 0.5f, 0.25f), 12.5f, 7.0f, false);
        w.registry.emplace<ActorBinding>(child, 3u, false);
        w.registry.emplace<MeshModel>(root, MeshModel{"assets/models/hero \"a\".glb", 2, 5, 1});
        w.registry.get<Name>(leaf).value = "Lamp \"A\"";
        w.environment.daylight = false;
        const std::string text = w.toJson();
        ObjectWorld r;
        std::string err;
        require(r.fromJson(text, &err), ("round trip parse: " + err).c_str());
        require(r.roots().size() == 1, "round trip roots");
        require(!r.environment.daylight, "round trip environment");
        const Entity rRoot = r.roots()[0];
        const MeshModel *rMesh = r.registry.try_get<MeshModel>(rRoot);
        require(rMesh && rMesh->asset == "assets/models/hero \"a\".glb" && rMesh->firstActor == 2 &&
                    rMesh->actorCount == 5 && rMesh->staticTiles == 1,
                "round trip mesh component");
        require(r.childrenOf(rRoot).size() == 2, "round trip children");
        const Entity rChild = r.childrenOf(rRoot)[0], rLeaf = r.childrenOf(rRoot)[1];
        require(r.registry.get<Name>(rLeaf).value == "Lamp \"A\"", "round trip name escaping");
        require(near(worldPos(r, rLeaf), worldPos(w, leaf)) && near(worldPos(r, rChild), worldPos(w, child)), "round trip transforms");
        const PointLight &pl = r.registry.get<PointLight>(rLeaf);
        require(!pl.enabled && std::abs(pl.intensity - 12.5f) < 1e-4f && std::abs(pl.color.g - 0.5f) < 1e-4f, "round trip light");
        require(r.registry.get<ActorBinding>(rChild).actor == 3u && !r.registry.get<ActorBinding>(rChild).visible, "round trip actor");
        require(r.toJson() == text, "saving a loaded world reproduces the file");

        // Independent instances share a pack but retain precise IDs, local parts
        // and different transforms when the hierarchy order changes.
        {
            ObjectWorld mixed;
            mixed.environment.standalone = true;
            const auto group = mixed.create("Folder");
            for (uint64_t id : {9007199254740993ull, 9007199254740994ull}) {
                auto owner = mixed.create("Cabin");
                mixed.registry.emplace<MeshModel>(owner, MeshModel{"assets/cabin.glb", -1, 0, -1, id, "assets/cabin.vera"});
                mixed.registry.get<Transform>(owner).position.x = double(id % 2);
                mixed.registry.emplace<ActorBinding>(mixed.create("Door", owner), 0u, false, id);
                if (id % 2 == 0) require(mixed.setParent(owner, group), "move instance under group");
            }
            const auto saved = mixed.toJson();
            ObjectWorld again;
            require(again.fromJson(saved, &err) && again.toJson() == saved && again.environment.standalone,
                    "live placement IDs, part visibility, pack paths and transforms survive save/load");
            require(!again.fromJson(R"({"objects":[{"id":1,"mesh":{"asset":"a","placement":"9"}},
                {"id":2,"mesh":{"asset":"b","placement":"9"}}]})", &err), "duplicate placement rejected");
            require(!again.fromJson(R"({"objects":[{"id":1,"actor":{"index":0,"placement":"7"}}]})", &err),
                    "unowned live part rejected");
            require(again.toJson() == saved, "bad placement on load preserves original world");
        }

        // A bad file is rejected and leaves the world as it was.
        require(!r.fromJson(R"({"objects":[{"id":1,"parent":9,"name":"x"}]})", &err), "unknown parent rejected");
        require(r.roots().size() == 1, "failed load leaves the world untouched");

        // Destroy removes the whole subtree.
        w.destroy(root);
        require(w.roots().empty() && w.registry.storage<entt::entity>().free_list() == 0, "destroy removes descendants");
        std::printf("object-world-test: OK\n");
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "object-world-test FAILED: %s\n", e.what());
        return 1;
    }
}

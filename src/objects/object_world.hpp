#pragma once
#include <entt/entity/registry.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// Game objects as an entity component system. An object is an entity with a name, a
// local transform and a place in the hierarchy; everything else it does comes from the
// components attached to it. This library has no renderer or UI dependencies.
namespace engine::objects {

using Entity = entt::entity;
inline constexpr Entity kNoEntity = entt::null;

// --- Components every object has ---

struct Name {
    std::string value;
};

// Position, rotation and scale relative to the parent (or the world for root objects).
// Position is 64-bit so objects keep their precision far from the origin.
struct Transform {
    glm::dvec3 position{0.0};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 scale{1.0f};

    glm::dmat4 matrix() const;
};

struct Hierarchy {
    Entity parent = kNoEntity;
    std::vector<Entity> children; // in display order
};

// Object-to-world matrix, refreshed by ObjectWorld::updateWorldTransforms().
struct WorldTransform {
    glm::dmat4 matrix{1.0};
};

// --- Optional components ---

// Omnidirectional light at the object's world position.
struct PointLight {
    glm::vec3 color{1.0f, 0.95f, 0.85f}; // linear RGB
    float intensity = 40.0f;              // radiant intensity multiplier
    float radius = 15.0f;                 // range in world units
    bool enabled = true;
};

// Drives one actor (a skinned or animated mesh part) of the renderer's loaded scene
// with this object's world transform and visibility.
struct ActorBinding {
    uint32_t actor = 0;
    bool visible = true;
};

// A model file shown at this object: the object's world transform places it. The scene
// the renderer loads is built from every object that has one, so several models,
// armatures included, can be on screen together. Each skinned or morphing part of the
// model becomes a child object with an ActorBinding.
struct MeshModel {
    std::string asset;   // model file (.glb, .gltf, .usd...), relative to the project or absolute
    // Where the model sits in the scene that was last built. -1 = not built yet.
    int firstActor = -1; // index of its first actor in that scene
    int actorCount = 0;
    int staticTiles = -1; // static meshes, which only move when the scene is rebuilt
};

// Scene-wide lighting settings saved with the objects.
struct Environment {
    bool daylight = true; // keep the sun and sky when point lights are in use
};

class ObjectWorld {
  public:
    entt::registry registry;
    Environment environment;

    // Create an object under parent (or at the root). Its transform starts at identity.
    Entity create(const std::string &name, Entity parent = kNoEntity);
    // Destroy an object and all of its descendants.
    void destroy(Entity e);
    void clear();
    bool valid(Entity e) const { return e != kNoEntity && registry.valid(e); }

    // Root objects in display order.
    const std::vector<Entity> &roots() const noexcept { return roots_; }
    Entity parentOf(Entity e) const;
    const std::vector<Entity> &childrenOf(Entity e) const;
    // True when e is ancestor itself or sits anywhere below it.
    bool isDescendantOf(Entity e, Entity ancestor) const;

    // Move child under newParent (kNoEntity = root). With keepWorld the object stays
    // where it is in the world and its local transform is recomputed. Returns false,
    // changing nothing, when the move would make an object its own ancestor.
    bool setParent(Entity child, Entity newParent, bool keepWorld = true);

    // Recompute every WorldTransform from the local transforms, parents first.
    void updateWorldTransforms();
    // World matrix computed on demand from the local transforms up the parent chain.
    glm::dmat4 worldMatrix(Entity e) const;
    // Set the local transform so the object's world matrix becomes m.
    void setWorldMatrix(Entity e, const glm::dmat4 &m);

    // Save or load every object as JSON. load replaces the current contents and leaves
    // them untouched on failure.
    bool save(const std::filesystem::path &file, std::string *error = nullptr) const;
    bool load(const std::filesystem::path &file, std::string *error = nullptr);
    std::string toJson() const;
    bool fromJson(const std::string &json, std::string *error = nullptr);

  private:
    std::vector<Entity> roots_;

    void unlink(Entity e);
    void updateSubtree(Entity e, const glm::dmat4 &parentWorld);
};

// Split an affine matrix into a Transform (translation, rotation, per-axis scale).
Transform decompose(const glm::dmat4 &m);

} // namespace engine::objects

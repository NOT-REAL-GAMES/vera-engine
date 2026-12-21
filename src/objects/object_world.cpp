#include "objects/object_world.hpp"
#include "core/json.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace engine::objects {
namespace json = engine::core::json;

glm::dmat4 Transform::matrix() const {
    glm::dmat4 m = glm::dmat4(glm::mat4_cast(rotation));
    m[0] *= double(scale.x);
    m[1] *= double(scale.y);
    m[2] *= double(scale.z);
    m[3] = glm::dvec4(position, 1.0);
    return m;
}

Transform decompose(const glm::dmat4 &m) {
    Transform t;
    t.position = glm::dvec3(m[3]);
    glm::dvec3 axis[3] = {glm::dvec3(m[0]), glm::dvec3(m[1]), glm::dvec3(m[2])};
    glm::dvec3 scale{glm::length(axis[0]), glm::length(axis[1]), glm::length(axis[2])};
    // A mirrored matrix keeps a proper rotation by flipping one scale axis.
    if (glm::dot(glm::cross(axis[0], axis[1]), axis[2]) < 0.0) {
        scale.x = -scale.x;
    }
    glm::dmat3 rot(1.0);
    for (int i = 0; i < 3; ++i)
        if (std::abs(scale[i]) > 1e-12)
            rot[i] = axis[i] / scale[i];
    t.rotation = glm::normalize(glm::quat(glm::quat_cast(rot)));
    t.scale = glm::vec3(scale);
    return t;
}

Entity ObjectWorld::create(const std::string &name, Entity parent) {
    const Entity e = registry.create();
    registry.emplace<Name>(e, name);
    registry.emplace<Transform>(e);
    registry.emplace<Hierarchy>(e);
    registry.emplace<WorldTransform>(e);
    if (valid(parent)) {
        registry.get<Hierarchy>(e).parent = parent;
        registry.get<Hierarchy>(parent).children.push_back(e);
        registry.get<WorldTransform>(e).matrix = worldMatrix(parent);
    } else {
        roots_.push_back(e);
    }
    return e;
}

void ObjectWorld::unlink(Entity e) {
    Hierarchy &h = registry.get<Hierarchy>(e);
    std::vector<Entity> &siblings = valid(h.parent) ? registry.get<Hierarchy>(h.parent).children : roots_;
    std::erase(siblings, e);
    h.parent = kNoEntity;
}

void ObjectWorld::destroy(Entity e) {
    if (!valid(e))
        return;
    // Copy: destroying children edits the list being walked.
    const std::vector<Entity> children = registry.get<Hierarchy>(e).children;
    for (Entity c : children)
        destroy(c);
    unlink(e);
    registry.destroy(e);
}

void ObjectWorld::clear() {
    environment = {};
    registry.clear();
    roots_.clear();
}

Entity ObjectWorld::parentOf(Entity e) const { return valid(e) ? registry.get<Hierarchy>(e).parent : kNoEntity; }

const std::vector<Entity> &ObjectWorld::childrenOf(Entity e) const {
    static const std::vector<Entity> none;
    return valid(e) ? registry.get<Hierarchy>(e).children : none;
}

bool ObjectWorld::isDescendantOf(Entity e, Entity ancestor) const {
    for (Entity cur = e; valid(cur); cur = parentOf(cur))
        if (cur == ancestor)
            return true;
    return false;
}

bool ObjectWorld::setParent(Entity child, Entity newParent, bool keepWorld) {
    if (!valid(child))
        return false;
    if (!valid(newParent))
        newParent = kNoEntity;
    if (newParent != kNoEntity && isDescendantOf(newParent, child))
        return false;
    if (parentOf(child) == newParent)
        return true;
    const glm::dmat4 world = worldMatrix(child);
    unlink(child);
    registry.get<Hierarchy>(child).parent = newParent;
    if (newParent != kNoEntity)
        registry.get<Hierarchy>(newParent).children.push_back(child);
    else
        roots_.push_back(child);
    if (keepWorld)
        setWorldMatrix(child, world);
    return true;
}

glm::dmat4 ObjectWorld::worldMatrix(Entity e) const {
    glm::dmat4 m(1.0);
    for (Entity cur = e; valid(cur); cur = parentOf(cur))
        m = registry.get<Transform>(cur).matrix() * m;
    return m;
}

void ObjectWorld::setWorldMatrix(Entity e, const glm::dmat4 &m) {
    if (!valid(e))
        return;
    const Entity parent = parentOf(e);
    const glm::dmat4 local = valid(parent) ? glm::inverse(worldMatrix(parent)) * m : m;
    registry.get<Transform>(e) = decompose(local);
}

void ObjectWorld::updateSubtree(Entity e, const glm::dmat4 &parentWorld) {
    const glm::dmat4 world = parentWorld * registry.get<Transform>(e).matrix();
    registry.get<WorldTransform>(e).matrix = world;
    for (Entity c : registry.get<Hierarchy>(e).children)
        updateSubtree(c, world);
}

void ObjectWorld::updateWorldTransforms() {
    for (Entity r : roots_)
        updateSubtree(r, glm::dmat4(1.0));
}

// --- JSON ---

namespace {

// Shortest text that reads back as exactly the same float or double.
template <class F> void writeNumber(std::ostringstream &os, F v) {
    char buf[40];
    const auto res = std::to_chars(buf, buf + sizeof(buf), v);
    os.write(buf, res.ptr - buf);
}

template <class V> void writeVec(std::ostringstream &os, const V &v, int n) {
    os << '[';
    for (int i = 0; i < n; ++i) {
        if (i) os << ", ";
        writeNumber(os, v[i]);
    }
    os << ']';
}

bool readNumbers(const json::Value *v, double *out, int n) {
    if (!v || v->type != json::Value::Array || int(v->arr.size()) != n)
        return false;
    for (int i = 0; i < n; ++i) {
        if (v->arr[i].type != json::Value::Number)
            return false;
        out[i] = v->arr[i].num;
    }
    return true;
}

double numberOr(const json::Value *v, double fallback) {
    return (v && v->type == json::Value::Number) ? v->num : fallback;
}

// JSON numbers cannot describe all placement IDs exactly.
bool placementId(const json::Value &value, uint64_t &id) {
    auto field = value.get("placement");
    if (!field) return true;
    if (field->type != json::Value::String) return false;
    auto end = field->str.data() + field->str.size();
    auto result = std::from_chars(field->str.data(), end, id);
    return result.ec == std::errc() && result.ptr == end && id != 0;
}

bool boolOr(const json::Value *v, bool fallback) { return (v && v->type == json::Value::Bool) ? v->b : fallback; }

} // namespace

std::string ObjectWorld::toJson() const {
    // Parents are written before their children, each with a small file-local id.
    std::vector<Entity> order;
    std::unordered_map<Entity, int> ids;
    auto visit = [&](auto &&self, Entity e) -> void {
        ids[e] = int(order.size()) + 1;
        order.push_back(e);
        for (Entity c : registry.get<Hierarchy>(e).children)
            self(self, c);
    };
    for (Entity r : roots_)
        visit(visit, r);

    std::ostringstream os;
    os << "{\n  \"version\": 1,\n  \"environment\": {\"daylight\": " << (environment.daylight ? "true" : "false")
       << (environment.standalone ? ", \"standalone\": true" : "") << "},\n  \"objects\": [";
    for (size_t k = 0; k < order.size(); ++k) {
        const Entity e = order[k];
        const Transform &t = registry.get<Transform>(e);
        const Entity parent = registry.get<Hierarchy>(e).parent;
        os << (k ? ",\n" : "\n") << "    {\"id\": " << ids[e] << ", \"parent\": " << (valid(parent) ? ids[parent] : 0)
           << ", \"name\": " << json::quote(registry.get<Name>(e).value);
        os << ",\n     \"position\": ";
        writeVec(os, t.position, 3);
        os << ", \"rotation\": ";
        const float q[4] = {t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w};
        writeVec(os, q, 4);
        os << ", \"scale\": ";
        writeVec(os, t.scale, 3);
        if (const PointLight *l = registry.try_get<PointLight>(e)) {
            os << ",\n     \"point_light\": {\"color\": ";
            writeVec(os, l->color, 3);
            os << ", \"intensity\": ";
            writeNumber(os, l->intensity);
            os << ", \"radius\": ";
            writeNumber(os, l->radius);
            os << ", \"enabled\": " << (l->enabled ? "true" : "false") << "}";
        }
        if (const MeshModel *m = registry.try_get<MeshModel>(e)) {
            os << ",\n     \"mesh\": {\"asset\": " << json::quote(m->asset);
            if (m->placement) {
                os << ", \"placement\": \"" << m->placement << "\", \"pack\": " << json::quote(m->pack);
            } else {
                os << ", \"first_actor\": " << m->firstActor << ", \"actor_count\": " << m->actorCount
                   << ", \"static_tiles\": " << m->staticTiles;
            }
            os << "}";
        }
        if (const ActorBinding *a = registry.try_get<ActorBinding>(e)) {
            os << ",\n     \"actor\": {\"index\": " << a->actor << ", \"visible\": " << (a->visible ? "true" : "false");
            if (a->placement) os << ", \"placement\": \"" << a->placement << "\"";
            os << "}";
        }
        os << "}";
    }
    os << "\n  ]\n}\n";
    return os.str();
}

bool ObjectWorld::fromJson(const std::string &text, std::string *error) {
    auto fail = [&](const std::string &msg) {
        if (error) *error = msg;
        return false;
    };
    json::Value root;
    std::string err;
    if (!json::parse(text, root, &err))
        return fail(err);
    const json::Value *objects = root.get("objects");
    if (root.type != json::Value::Object || !objects || objects->type != json::Value::Array)
        return fail("expected an object with an \"objects\" array");

    // Build into a scratch world so a bad file leaves this one untouched.
    ObjectWorld loaded;
    std::unordered_map<int, Entity> byId;
    std::unordered_map<uint64_t, Entity> placements;
    std::unordered_map<uint64_t, std::unordered_set<uint32_t>> parts;
    for (const json::Value &o : objects->arr) {
        if (o.type != json::Value::Object)
            return fail("each entry of \"objects\" must be an object");
        const int id = int(numberOr(o.get("id"), 0));
        const int parentId = int(numberOr(o.get("parent"), 0));
        if (id <= 0 || byId.count(id))
            return fail("object ids must be unique positive numbers");
        Entity parent = kNoEntity;
        if (parentId != 0) {
            auto it = byId.find(parentId);
            if (it == byId.end())
                return fail("object " + std::to_string(id) + " names a parent that does not come before it");
            parent = it->second;
        }
        const json::Value *name = o.get("name");
        const Entity e = loaded.create(name && name->type == json::Value::String ? name->str : "Object", parent);
        byId[id] = e;

        Transform &t = loaded.registry.get<Transform>(e);
        double v[4];
        if (readNumbers(o.get("position"), v, 3)) t.position = {v[0], v[1], v[2]};
        if (readNumbers(o.get("rotation"), v, 4)) {
            const glm::quat q{float(v[3]), float(v[0]), float(v[1]), float(v[2])};
            // Renormalize only when the file is visibly off, so a saved rotation loads back bit for bit.
            const float len = glm::length(q);
            if (len > 1e-6f) t.rotation = std::abs(len - 1.0f) > 1e-4f ? q / len : q;
        }
        if (readNumbers(o.get("scale"), v, 3)) t.scale = {float(v[0]), float(v[1]), float(v[2])};

        if (const json::Value *l = o.get("point_light"); l && l->type == json::Value::Object) {
            PointLight &pl = loaded.registry.emplace<PointLight>(e);
            if (readNumbers(l->get("color"), v, 3)) pl.color = {float(v[0]), float(v[1]), float(v[2])};
            pl.intensity = float(numberOr(l->get("intensity"), pl.intensity));
            pl.radius = float(numberOr(l->get("radius"), pl.radius));
            pl.enabled = boolOr(l->get("enabled"), true);
        }
        if (const json::Value *m = o.get("mesh"); m && m->type == json::Value::Object) {
            const json::Value *asset = m->get("asset");
            if (!asset || asset->type != json::Value::String || asset->str.empty())
                return fail("object " + std::to_string(id) + " has a mesh without an asset");
            MeshModel &mm = loaded.registry.emplace<MeshModel>(e);
            mm.asset = asset->str;
            if (!placementId(*m, mm.placement)) return fail("invalid mesh placement");
            if (mm.placement) {
                if (!placements.emplace(mm.placement, e).second) return fail("duplicate mesh placement");
                if (auto pack = m->get("pack"); pack && pack->type == json::Value::String)
                    mm.pack = pack->str;
            }
            mm.firstActor = int(numberOr(m->get("first_actor"), -1.0));
            mm.actorCount = int(numberOr(m->get("actor_count"), 0.0));
            mm.staticTiles = int(numberOr(m->get("static_tiles"), -1.0));
        }
        if (const json::Value *a = o.get("actor"); a && a->type == json::Value::Object) {
            const double index = numberOr(a->get("index"), -1.0);
            if (index < 0.0 || index > UINT32_MAX || std::floor(index) != index)
                return fail("object " + std::to_string(id) + " has an actor without an index");
            ActorBinding &ab = loaded.registry.emplace<ActorBinding>(e);
            ab.actor = uint32_t(index);
            ab.visible = boolOr(a->get("visible"), true);
            if (!placementId(*a, ab.placement)) return fail("invalid part placement");
            if (ab.placement && (!placements.contains(ab.placement) ||
                !loaded.isDescendantOf(parent, placements.at(ab.placement)) ||
                !parts[ab.placement].insert(ab.actor).second))
                return fail("a mesh part needs a unique local index under its placement");
        }
    }
    if (const json::Value *env = root.get("environment"); env && env->type == json::Value::Object) {
        loaded.environment.daylight = boolOr(env->get("daylight"), true);
        loaded.environment.standalone = boolOr(env->get("standalone"), false);
    }
    loaded.updateWorldTransforms();
    environment = loaded.environment;
    registry = std::move(loaded.registry);
    roots_ = std::move(loaded.roots_);
    return true;
}

bool ObjectWorld::save(const std::filesystem::path &file, std::string *error) const {
    std::error_code ec;
    if (file.has_parent_path())
        std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream ofs(file, std::ios::binary);
    if (!ofs) {
        if (error) *error = "cannot write '" + file.string() + "'";
        return false;
    }
    ofs << toJson();
    return bool(ofs);
}

bool ObjectWorld::load(const std::filesystem::path &file, std::string *error) {
    std::ifstream ifs(file, std::ios::binary);
    if (!ifs) {
        if (error) *error = "cannot read '" + file.string() + "'";
        return false;
    }
    std::stringstream ss;
    ss << ifs.rdbuf();
    std::string err;
    if (!fromJson(ss.str(), &err)) {
        if (error) *error = file.string() + ": " + err;
        return false;
    }
    return true;
}

} // namespace engine::objects

#include "core/project_config.hpp"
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
struct JVal {
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;
    double num = 0.0;
    bool b = false;
    std::string str;
    std::vector<JVal> arr;
    std::unordered_map<std::string, JVal> obj;

    const JVal *get(const std::string &k) const {
        if (type != Object) return nullptr;
        auto it = obj.find(k);
        return it == obj.end() ? nullptr : &it->second;
    }
};

struct Parser {
    const std::string &s;
    size_t i = 0;
    std::string err;
    int depth = 0;

    void skipWs() {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
            ++i;
    }
    bool parseString(std::string &out) {
        skipWs();
        if (i >= s.size() || s[i] != '"') { err = "expected '\"'"; return false; }
        ++i;
        out.clear();
        while (i < s.size()) {
            char c = s[i++];
            if (c == '"') return true;
            if (c == '\\' && i < s.size()) {
                char e = s[i++];
                switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        err = "unterminated string";
        return false;
    }
    bool parseValue(JVal &v) {
        skipWs();
        if (i >= s.size()) { err = "unexpected EOF"; return false; }
        if (depth > 64) { err = "nesting too deep"; return false; }
        char c = s[i];
        if (c == '"') {
            v.type = JVal::String;
            return parseString(v.str);
        }
        if (c == '{') {
            v.type = JVal::Object;
            ++i;
            ++depth;
            skipWs();
            if (i < s.size() && s[i] == '}') { ++i; --depth; return true; }
            for (;;) {
                std::string k;
                if (!parseString(k)) return false;
                skipWs();
                if (i >= s.size() || s[i] != ':') { err = "expected ':'"; return false; }
                ++i;
                JVal val;
                if (!parseValue(val)) return false;
                v.obj[std::move(k)] = std::move(val);
                skipWs();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == '}') { ++i; --depth; return true; }
                err = "expected ',' or '}'";
                return false;
            }
        }
        if (c == '[') {
            v.type = JVal::Array;
            ++i;
            ++depth;
            skipWs();
            if (i < s.size() && s[i] == ']') { ++i; --depth; return true; }
            for (;;) {
                JVal elem;
                if (!parseValue(elem)) return false;
                v.arr.push_back(std::move(elem));
                skipWs();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == ']') { ++i; --depth; return true; }
                err = "expected ',' or ']'";
                return false;
            }
        }
        if (c == 't' && s.compare(i, 4, "true") == 0) { v.type = JVal::Bool; v.b = true; i += 4; return true; }
        if (c == 'f' && s.compare(i, 5, "false") == 0) { v.type = JVal::Bool; v.b = false; i += 5; return true; }
        if (c == 'n' && s.compare(i, 4, "null") == 0) { v.type = JVal::Null; i += 4; return true; }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            size_t start = i;
            if (s[i] == '-') ++i;
            while (i < s.size() && (std::isdigit(static_cast<unsigned char>(s[i])) ||
                                    s[i] == '.' || s[i] == 'e' || s[i] == 'E' || s[i] == '+' || s[i] == '-'))
                ++i;
            v.type = JVal::Number;
            try {
                v.num = std::stod(s.substr(start, i - start));
            } catch (...) {
                err = "invalid number";
                return false;
            }
            return true;
        }
        err = std::string("unexpected char '") + c + "'";
        return false;
    }
};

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
    Parser p{json};
    JVal root;
    // Skip UTF-8 BOM if present
    if (json.size() >= 3 && static_cast<unsigned char>(json[0]) == 0xEF &&
        static_cast<unsigned char>(json[1]) == 0xBB && static_cast<unsigned char>(json[2]) == 0xBF)
        p.i = 3;
    if (!p.parseValue(root)) {
        if (error) *error = "project.json: JSON parse error: " + p.err;
        return false;
    }
    p.skipWs();
    if (p.i != json.size()) {
        if (error) *error = "project.json: trailing characters after JSON document";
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

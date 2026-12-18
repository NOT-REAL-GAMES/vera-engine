#include "graph/biome_json.hpp"
#include <cctype>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <unordered_map>

namespace engine::graph {
namespace {

std::string escapeJson(const std::string &s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default: out.push_back(c); break;
        }
    }
    return out;
}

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
    float asFloat(float def = 0.0f) const { return type == Number ? float(num) : def; }
    int asInt(int def = 0) const { return type == Number ? int(std::llround(num)) : def; }
    uint64_t asU64(uint64_t def = 0) const { return type == Number ? uint64_t(std::llround(num)) : def; }
    uint32_t asU32(uint32_t def = 0) const { return type == Number ? uint32_t(std::llround(num)) : def; }
    std::string asStr(const std::string &def = "") const { return type == String ? str : def; }
};

struct Parser {
    const std::string &s;
    size_t i = 0;
    std::string err;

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
        char c = s[i];
        if (c == '"') {
            v.type = JVal::String;
            return parseString(v.str);
        }
        if (c == '{') {
            v.type = JVal::Object;
            ++i;
            skipWs();
            if (i < s.size() && s[i] == '}') { ++i; return true; }
            for (;;) {
                std::string k;
                if (!parseString(k)) return false;
                skipWs();
                if (i >= s.size() || s[i] != ':') { err = "expected ':'"; return false; }
                ++i;
                JVal val;
                if (!parseValue(val)) return false;
                v.obj.emplace(std::move(k), std::move(val));
                skipWs();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == '}') { ++i; return true; }
                err = "expected ',' or '}'";
                return false;
            }
        }
        if (c == '[') {
            v.type = JVal::Array;
            ++i;
            skipWs();
            if (i < s.size() && s[i] == ']') { ++i; return true; }
            for (;;) {
                JVal elem;
                if (!parseValue(elem)) return false;
                v.arr.push_back(std::move(elem));
                skipWs();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == ']') { ++i; return true; }
                err = "expected ',' or ']'";
                return false;
            }
        }
        if (c == 't' && s.compare(i, 4, "true") == 0) {
            v.type = JVal::Bool; v.b = true; i += 4; return true;
        }
        if (c == 'f' && s.compare(i, 5, "false") == 0) {
            v.type = JVal::Bool; v.b = false; i += 5; return true;
        }
        if (c == 'n' && s.compare(i, 4, "null") == 0) {
            v.type = JVal::Null; i += 4; return true;
        }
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

} // namespace

std::string serializeBiomeGraphJson(const BiomeGraph &graph) {
    std::ostringstream os;
    os << std::setprecision(7);
    os << "{\n";
    os << "  \"version\": 1,\n";
    os << "  \"name\": \"" << escapeJson(graph.name) << "\",\n";
    os << "  \"seed\": " << graph.seed << ",\n";
    os << "  \"nodes\": [\n";
    for (size_t ni = 0; ni < graph.nodes.size(); ++ni) {
        const auto &n = graph.nodes[ni];
        os << "    {\n";
        os << "      \"id\": " << n.id << ",\n";
        os << "      \"kind\": \"" << nodeKindMeta(n.kind).idName << "\",\n";
        os << "      \"label\": \"" << escapeJson(n.label) << "\",\n";
        os << "      \"pos\": [" << n.posX << ", " << n.posY << "],\n";
        os << "      \"params\": {"
           << "\"value\": " << n.params.value
           << ", \"minVal\": " << n.params.minVal
           << ", \"maxVal\": " << n.params.maxVal
           << ", \"outMin\": " << n.params.outMin
           << ", \"outMax\": " << n.params.outMax
           << ", \"smoothness\": " << n.params.smoothness
           << ", \"steps\": " << n.params.steps
           << ", \"scale\": " << n.params.scale
           << ", \"octaves\": " << n.params.octaves
           << ", \"lacunarity\": " << n.params.lacunarity
           << ", \"gain\": " << n.params.gain
           << ", \"warpAmp\": " << n.params.warpAmp
           << ", \"seedOffset\": " << n.params.seedOffset
           << ", \"materialId\": " << n.params.materialId
           << ", \"tempScale\": " << n.params.tempScale
           << ", \"moistScale\": " << n.params.moistScale
           << ", \"contScale\": " << n.params.contScale
           << ", \"sharpness\": " << n.params.sharpness
           << ", \"biomeTemp\": [" << n.params.biomeTemp[0] << ", " << n.params.biomeTemp[1]
           << ", " << n.params.biomeTemp[2] << ", " << n.params.biomeTemp[3] << "]"
           << ", \"biomeMoist\": [" << n.params.biomeMoist[0] << ", " << n.params.biomeMoist[1]
           << ", " << n.params.biomeMoist[2] << ", " << n.params.biomeMoist[3] << "]"
           << ", \"riverWidth\": " << n.params.riverWidth
           << ", \"riverDepth\": " << n.params.riverDepth
           << ", \"strength\": " << n.params.strength
           << ", \"ridgeSharpness\": " << n.params.ridgeSharpness
           << ", \"talusBias\": " << n.params.talusBias
           << ", \"curveCount\": " << n.params.curveCount
           << ", \"curveT\": [";
        for (int ci = 0; ci < NodeParams::kMaxCurvePoints; ++ci)
            os << (ci ? ", " : "") << n.params.curveT[ci];
        os << "], \"curveV\": [";
        for (int ci = 0; ci < NodeParams::kMaxCurvePoints; ++ci)
            os << (ci ? ", " : "") << n.params.curveV[ci];
        os << "]}\n";
        os << "    }" << (ni + 1 < graph.nodes.size() ? "," : "") << "\n";
    }
    os << "  ],\n";
    os << "  \"links\": [\n";
    bool firstLink = true;
    for (const auto &l : graph.links) {
        const Pin *src = graph.findPin(l.fromPin);
        const Pin *dst = graph.findPin(l.toPin);
        if (!src || !dst) continue;
        const Node *sn = graph.findNode(src->nodeId);
        const Node *dn = graph.findNode(dst->nodeId);
        if (!sn || !dn) continue;
        size_t sIdx = 0, dIdx = 0;
        for (size_t i = 0; i < sn->outputs.size(); ++i)
            if (sn->outputs[i].id == src->id) sIdx = i;
        for (size_t i = 0; i < dn->inputs.size(); ++i)
            if (dn->inputs[i].id == dst->id) dIdx = i;
        if (!firstLink) os << ",\n";
        firstLink = false;
        os << "    {\"fromNode\": " << sn->id << ", \"fromSlot\": " << sIdx
           << ", \"toNode\": " << dn->id << ", \"toSlot\": " << dIdx << "}";
    }
    if (!firstLink) os << "\n";
    os << "  ]";
    if (graph.useCustomPalette) {
        os << ",\n  \"useCustomPalette\": true,\n  \"palette\": [\n";
        for (size_t pi = 0; pi < graph.palette.size(); ++pi) {
            const auto &m = graph.palette[pi];
            os << "    {\"base_color\": [" << m.base_color[0] << ", " << m.base_color[1] << ", " << m.base_color[2]
               << "], \"roughness\": " << m.roughness
               << ", \"emissive\": [" << m.emissive[0] << ", " << m.emissive[1] << ", " << m.emissive[2]
               << "], \"metallic\": " << m.metallic
               << ", \"flags\": " << m.flags << "}"
               << (pi + 1 < graph.palette.size() ? "," : "") << "\n";
        }
        os << "  ]\n";
    } else {
        os << "\n";
    }
    os << "}\n";
    return os.str();
}

bool deserializeBiomeGraphJson(const std::string &json, BiomeGraph &outGraph, std::string *error) {
    Parser p{json};
    JVal root;
    if (!p.parseValue(root) || root.type != JVal::Object) {
        if (error) *error = p.err.empty() ? "root must be JSON object" : p.err;
        return false;
    }

    BiomeGraph g;
    if (const auto *nm = root.get("name")) g.name = nm->asStr("Loaded Biome");
    if (const auto *sd = root.get("seed")) g.seed = sd->asU64(1337);

    const auto *nodesArr = root.get("nodes");
    if (!nodesArr || nodesArr->type != JVal::Array) {
        if (error) *error = "missing 'nodes' array";
        return false;
    }

    std::unordered_map<uint32_t, uint32_t> idMap;
    for (const auto &nv : nodesArr->arr) {
        if (nv.type != JVal::Object) continue;
        const auto *kv = nv.get("kind");
        if (!kv) continue;
        auto kind = nodeKindFromName(kv->asStr());
        if (!kind) {
            if (error) *error = "unknown node kind: " + kv->asStr();
            return false;
        }
        float px = 0.0f, py = 0.0f;
        if (const auto *pos = nv.get("pos"); pos && pos->type == JVal::Array && pos->arr.size() >= 2) {
            px = pos->arr[0].asFloat();
            py = pos->arr[1].asFloat();
        }
        std::string lbl = nv.get("label") ? nv.get("label")->asStr() : "";
        uint32_t newId = g.addNode(*kind, px, py, lbl);
        if (const auto *oid = nv.get("id"))
            idMap[oid->asU32()] = newId;
        if (Node *n = g.findNode(newId)) {
            if (const auto *pr = nv.get("params"); pr && pr->type == JVal::Object) {
                auto gf = [&](const char *k, float &dst) { if (const auto *v = pr->get(k)) dst = v->asFloat(dst); };
                auto gi = [&](const char *k, int &dst) { if (const auto *v = pr->get(k)) dst = v->asInt(dst); };
                gf("value", n->params.value);
                gf("minVal", n->params.minVal);
                gf("maxVal", n->params.maxVal);
                gf("outMin", n->params.outMin);
                gf("outMax", n->params.outMax);
                gf("smoothness", n->params.smoothness);
                gi("steps", n->params.steps);
                gf("scale", n->params.scale);
                gi("octaves", n->params.octaves);
                gf("lacunarity", n->params.lacunarity);
                gf("gain", n->params.gain);
                gf("warpAmp", n->params.warpAmp);
                gi("seedOffset", n->params.seedOffset);
                if (const auto *m = pr->get("materialId"))
                    n->params.materialId = uint16_t(m->asInt(0) % 24);
                gf("tempScale", n->params.tempScale);
                gf("moistScale", n->params.moistScale);
                gf("contScale", n->params.contScale);
                gf("sharpness", n->params.sharpness);
                gf("riverWidth", n->params.riverWidth);
                gf("riverDepth", n->params.riverDepth);
                gf("strength", n->params.strength);
                gf("ridgeSharpness", n->params.ridgeSharpness);
                gf("talusBias", n->params.talusBias);
                gi("curveCount", n->params.curveCount);
                n->params.curveCount = std::clamp(n->params.curveCount, 2, NodeParams::kMaxCurvePoints);
                auto readArr = [&](const char *k, float *dst, size_t maxN) {
                    if (const auto *a = pr->get(k); a && a->type == JVal::Array) {
                        for (size_t i = 0; i < std::min(maxN, a->arr.size()); ++i)
                            dst[i] = a->arr[i].asFloat(dst[i]);
                    }
                };
                readArr("biomeTemp", n->params.biomeTemp.data(), 4);
                readArr("biomeMoist", n->params.biomeMoist.data(), 4);
                readArr("curveT", n->params.curveT.data(), NodeParams::kMaxCurvePoints);
                readArr("curveV", n->params.curveV.data(), NodeParams::kMaxCurvePoints);
            }
        }
    }

    if (const auto *palArr = root.get("palette"); palArr && palArr->type == JVal::Array && !palArr->arr.empty()) {
        g.useCustomPalette = root.get("useCustomPalette") ? root.get("useCustomPalette")->b : true;
        const size_t n = std::min<size_t>(palArr->arr.size(), g.palette.size());
        for (size_t i = 0; i < n; ++i) {
            const auto &mv = palArr->arr[i];
            if (mv.type != JVal::Object) continue;
            auto &dst = g.palette[i];
            if (const auto *bc = mv.get("base_color"); bc && bc->type == JVal::Array && bc->arr.size() >= 3) {
                dst.base_color[0] = bc->arr[0].asFloat(dst.base_color[0]);
                dst.base_color[1] = bc->arr[1].asFloat(dst.base_color[1]);
                dst.base_color[2] = bc->arr[2].asFloat(dst.base_color[2]);
            }
            if (const auto *r = mv.get("roughness")) dst.roughness = r->asFloat(dst.roughness);
            if (const auto *em = mv.get("emissive"); em && em->type == JVal::Array && em->arr.size() >= 3) {
                dst.emissive[0] = em->arr[0].asFloat(dst.emissive[0]);
                dst.emissive[1] = em->arr[1].asFloat(dst.emissive[1]);
                dst.emissive[2] = em->arr[2].asFloat(dst.emissive[2]);
            }
            if (const auto *mt = mv.get("metallic")) dst.metallic = mt->asFloat(dst.metallic);
            if (const auto *fl = mv.get("flags")) dst.flags = fl->asU32(dst.flags);
        }
    }

    if (const auto *linksArr = root.get("links"); linksArr && linksArr->type == JVal::Array) {
        for (const auto &lv : linksArr->arr) {
            if (lv.type != JVal::Object) continue;
            uint32_t fn = lv.get("fromNode") ? lv.get("fromNode")->asU32() : 0;
            uint32_t fs = lv.get("fromSlot") ? lv.get("fromSlot")->asU32() : 0;
            uint32_t tn = lv.get("toNode") ? lv.get("toNode")->asU32() : 0;
            uint32_t ts = lv.get("toSlot") ? lv.get("toSlot")->asU32() : 0;
            auto itF = idMap.find(fn);
            auto itT = idMap.find(tn);
            if (itF == idMap.end() || itT == idMap.end()) continue;
            uint32_t fp = g.outputPin(itF->second, fs);
            uint32_t tp = g.inputPin(itT->second, ts);
            if (fp && tp)
                g.addLink(fp, tp);
        }
    }

    outGraph = std::move(g);
    return true;
}

bool saveBiomeGraphFile(const std::string &path, const BiomeGraph &graph, std::string *error) {
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) {
        if (error) *error = "Cannot open file for writing: " + path;
        return false;
    }
    ofs << serializeBiomeGraphJson(graph);
    if (!ofs.good()) {
        if (error) *error = "Write error: " + path;
        return false;
    }
    return true;
}

bool loadBiomeGraphFile(const std::string &path, BiomeGraph &outGraph, std::string *error) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        if (error) *error = "Cannot open file for reading: " + path;
        return false;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return deserializeBiomeGraphJson(ss.str(), outGraph, error);
}

} // namespace engine::graph

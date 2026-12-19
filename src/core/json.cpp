#include "core/json.hpp"
#include <cctype>
#include <cstdio>

namespace engine::core::json {
namespace {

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
    bool parseValue(Value &v) {
        skipWs();
        if (i >= s.size()) { err = "unexpected EOF"; return false; }
        if (depth > 64) { err = "nesting too deep"; return false; }
        char c = s[i];
        if (c == '"') {
            v.type = Value::String;
            return parseString(v.str);
        }
        if (c == '{') {
            v.type = Value::Object;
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
                Value val;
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
            v.type = Value::Array;
            ++i;
            ++depth;
            skipWs();
            if (i < s.size() && s[i] == ']') { ++i; --depth; return true; }
            for (;;) {
                Value elem;
                if (!parseValue(elem)) return false;
                v.arr.push_back(std::move(elem));
                skipWs();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == ']') { ++i; --depth; return true; }
                err = "expected ',' or ']'";
                return false;
            }
        }
        if (c == 't' && s.compare(i, 4, "true") == 0) { v.type = Value::Bool; v.b = true; i += 4; return true; }
        if (c == 'f' && s.compare(i, 5, "false") == 0) { v.type = Value::Bool; v.b = false; i += 5; return true; }
        if (c == 'n' && s.compare(i, 4, "null") == 0) { v.type = Value::Null; i += 4; return true; }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            size_t start = i;
            if (s[i] == '-') ++i;
            while (i < s.size() && (std::isdigit(static_cast<unsigned char>(s[i])) ||
                                    s[i] == '.' || s[i] == 'e' || s[i] == 'E' || s[i] == '+' || s[i] == '-'))
                ++i;
            v.type = Value::Number;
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

bool parse(const std::string &text, Value &out, std::string *error) {
    Parser p{text};
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF)
        p.i = 3;
    Value root;
    if (!p.parseValue(root)) {
        if (error) *error = "JSON parse error: " + p.err;
        return false;
    }
    p.skipWs();
    if (p.i != text.size()) {
        if (error) *error = "trailing characters after JSON document";
        return false;
    }
    out = std::move(root);
    return true;
}

std::string quote(const std::string &s) {
    std::string out = "\"";
    for (char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", unsigned(static_cast<unsigned char>(c)));
                out += buf;
            } else {
                out.push_back(c);
            }
        }
    }
    out.push_back('"');
    return out;
}

} // namespace engine::core::json

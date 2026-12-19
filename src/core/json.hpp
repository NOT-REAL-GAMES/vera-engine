#pragma once
#include <string>
#include <unordered_map>
#include <vector>

// Small dependency-free JSON reader shared by the engine's own file formats.
namespace engine::core::json {

struct Value {
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;
    double num = 0.0;
    bool b = false;
    std::string str;
    std::vector<Value> arr;
    std::unordered_map<std::string, Value> obj;

    const Value *get(const std::string &k) const {
        if (type != Object) return nullptr;
        auto it = obj.find(k);
        return it == obj.end() ? nullptr : &it->second;
    }
};

// Parse a complete JSON document. Returns false with a message in *error on malformed
// input or trailing characters. A leading UTF-8 byte order mark is skipped.
bool parse(const std::string &text, Value &out, std::string *error = nullptr);

// Quote and escape a string for writing JSON by hand.
std::string quote(const std::string &s);

} // namespace engine::core::json

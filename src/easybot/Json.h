#pragma once

#include <string>

#include <nlohmann/json.hpp>

namespace easybot {

inline std::string jsonStr(nlohmann::json const& j, char const* key, std::string def = {}) {
    auto it = j.find(key);
    if (it == j.end()) {
        return def;
    }
    if (it->is_string()) {
        return it->get<std::string>();
    }
    if (it->is_number_integer()) {
        return std::to_string(it->get<long long>());
    }
    return def;
}

inline bool jsonBool(nlohmann::json const& j, char const* key, bool def = false) {
    auto it = j.find(key);
    if (it == j.end()) {
        return def;
    }
    if (it->is_boolean()) {
        return it->get<bool>();
    }
    if (it->is_number_integer()) {
        return it->get<long long>() != 0;
    }
    return def;
}

inline int jsonInt(nlohmann::json const& j, char const* key, int def = 0) {
    auto it = j.find(key);
    if (it == j.end()) {
        return def;
    }
    if (it->is_number_integer()) {
        return it->get<int>();
    }
    if (it->is_string()) {
        try {
            return std::stoi(it->get<std::string>());
        } catch (...) {
            return def;
        }
    }
    return def;
}

} // namespace easybot

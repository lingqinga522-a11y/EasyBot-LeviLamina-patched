#include "easybot/UpdateChecker.h"

#include "easybot/Http.h"

#include <cstdlib>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace easybot {

namespace {

std::vector<int> parseVersion(std::string version) {
    if (!version.empty() && (version.front() == 'v' || version.front() == 'V')) {
        version.erase(version.begin());
    }
    std::vector<int> parts;
    std::string      current;
    for (char c : version) {
        if (c >= '0' && c <= '9') {
            current.push_back(c);
        } else {
            parts.push_back(current.empty() ? 0 : std::atoi(current.c_str()));
            current.clear();
            if (c == '-') {
                break;
            }
        }
    }
    parts.push_back(current.empty() ? 0 : std::atoi(current.c_str()));
    while (parts.size() < 3) {
        parts.push_back(0);
    }
    return parts;
}

bool isNewer(std::string const& latest, std::string const& current) {
    auto a = parseVersion(latest);
    auto b = parseVersion(current);
    for (std::size_t i = 0; i < 3; ++i) {
        if (a[i] != b[i]) {
            return a[i] > b[i];
        }
    }
    return false;
}

} // namespace

UpdateInfo UpdateChecker::check(std::string const& repository, std::string const& currentVersion) {
    UpdateInfo info;

    std::string body;
    if (!http::get("api.github.com", "/repos/" + repository + "/releases/latest", body)) {
        return info;
    }

    auto json = nlohmann::json::parse(body, nullptr, false);
    if (json.is_discarded() || !json.is_object()) {
        return info;
    }

    info.checked = true;
    info.latest  = json.value("tag_name", std::string{});
    info.url     = json.value("html_url", std::string{});
    if (info.latest.empty()) {
        return info;
    }
    if (json.value("draft", false) || json.value("prerelease", false)) {
        return info;
    }
    info.hasUpdate = isNewer(info.latest, currentVersion);
    return info;
}

} // namespace easybot

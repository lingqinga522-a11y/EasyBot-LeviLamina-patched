#include "easybot/Lang.h"

#include <cctype>
#include <fstream>
#include <system_error>

namespace easybot {

namespace {

// 支持 %1$s / %2$d 与无索引的 %s / %d；%% 视为字面量 %
std::string formatParams(std::string const& tpl, std::vector<std::string> const& params) {
    std::string out;
    out.reserve(tpl.size() + 16);
    std::size_t next = 0;
    for (std::size_t i = 0; i < tpl.size(); ++i) {
        char c = tpl[i];
        if (c != '%') {
            out.push_back(c);
            continue;
        }
        if (i + 1 < tpl.size() && tpl[i + 1] == '%') {
            out.push_back('%');
            ++i;
            continue;
        }
        std::size_t j          = i + 1;
        std::size_t index      = 0;
        bool        hasIndex   = false;
        while (j < tpl.size() && std::isdigit(static_cast<unsigned char>(tpl[j]))) {
            index    = index * 10 + static_cast<std::size_t>(tpl[j] - '0');
            hasIndex = true;
            ++j;
        }
        if (hasIndex && j < tpl.size() && tpl[j] == '$') {
            ++j;
        }
        if (j < tpl.size() && (tpl[j] == 's' || tpl[j] == 'd')) {
            std::size_t slot = hasIndex ? (index > 0 ? index - 1 : 0) : next++;
            if (slot < params.size()) {
                out += params[slot];
            }
            i = j;
            continue;
        }
        out.push_back(c);
    }
    return out;
}

bool readLangFile(std::filesystem::path const& path, std::unordered_map<std::string, std::string>& entries) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        return false;
    }
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || line.front() == '#') {
            continue;
        }
        auto eq = line.find('=');
        if (eq == std::string::npos || eq == 0) {
            continue;
        }
        entries.emplace(line.substr(0, eq), line.substr(eq + 1));
    }
    return !entries.empty();
}

} // namespace

void VanillaLang::load(std::filesystem::path const& bdsRoot) {
    std::unordered_map<std::string, std::string> entries;

    std::filesystem::path packs = bdsRoot / "resource_packs";
    std::vector<std::filesystem::path> candidates;
    for (char const* code : {"zh_CN.lang", "en_US.lang"}) {
        std::error_code ec;
        if (!std::filesystem::is_directory(packs, ec)) {
            break;
        }
        for (auto const& entry : std::filesystem::directory_iterator(packs, ec)) {
            if (!entry.is_directory()) {
                continue;
            }
            auto file = entry.path() / "texts" / code;
            std::error_code existsError;
            if (std::filesystem::exists(file, existsError)) {
                candidates.push_back(file);
            }
        }
        if (!candidates.empty()) {
            break;
        }
    }

    std::filesystem::path used;
    for (auto const& candidate : candidates) {
        if (readLangFile(candidate, entries)) {
            used = candidate;
            break;
        }
    }

    std::lock_guard lock(mMutex);
    mEntries = std::move(entries);
    mLoaded  = !mEntries.empty();
    if (!used.empty()) {
        mSource = used;
    }
}

std::string VanillaLang::translate(std::string const& key, std::vector<std::string> const& params) const {
    std::lock_guard lock(mMutex);
    auto            it = mEntries.find(key);
    if (it == mEntries.end()) {
        return {};
    }
    return formatParams(it->second, params);
}

bool VanillaLang::loaded() const {
    std::lock_guard lock(mMutex);
    return mLoaded;
}

} // namespace easybot

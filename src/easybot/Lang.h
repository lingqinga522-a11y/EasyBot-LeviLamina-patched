#pragma once

#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace easybot {

// 读取 BDS resource_packs 里的原版语言文件，用于翻译 death.* 等原版消息键。
class VanillaLang {
public:
    void load(std::filesystem::path const& bdsRoot);

    [[nodiscard]] std::string translate(std::string const& key, std::vector<std::string> const& params) const;
    [[nodiscard]] bool        loaded() const;

private:
    mutable std::mutex                          mMutex;
    std::unordered_map<std::string, std::string> mEntries;
    std::filesystem::path                        mSource;
    bool                                         mLoaded = false;
};

} // namespace easybot

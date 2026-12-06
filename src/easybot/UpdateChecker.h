#pragma once

#include <string>

namespace easybot {

struct UpdateInfo {
    bool        checked   = false; // 是否成功查询到发布信息
    bool        hasUpdate = false; // 是否有比当前更新的版本
    std::string latest;            // 最新 tag，如 v1.1.0
    std::string url;               // 发布页地址
};

// 通过 GitHub API 检测更新（WinHTTP，阻塞调用，需在后台线程执行）
class UpdateChecker {
public:
    [[nodiscard]] static UpdateInfo check(std::string const& repository, std::string const& currentVersion);
};

} // namespace easybot

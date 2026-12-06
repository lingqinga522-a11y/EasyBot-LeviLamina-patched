#pragma once

#include <atomic>
#include <filesystem>
#include <string>
#include <thread>

namespace easybot {

// bStats 统计（仅匿名上报服务器环境，可在 config/bstats.json 里关闭）
class BStats {
public:
    void start(std::filesystem::path const& configDir);
    void stop();

private:
    void run(std::string serverUuid);
    void submit(std::string const& serverUuid);

    std::thread       mThread;
    std::atomic<bool> mStop{false};
};

} // namespace easybot

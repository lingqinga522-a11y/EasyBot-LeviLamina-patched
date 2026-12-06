#include "easybot/BStats.h"

#include "easybot/Http.h"
#include "easybot/Utils.h"
#include "easybot/Version.h"

#include "ll/api/service/Bedrock.h"
#include "ll/api/thread/ServerThreadExecutor.h"
#include "ll/api/utils/SystemUtils.h"

#include "mc/common/BuildInfo.h"
#include "mc/common/Common.h"
#include "mc/world/level/Level.h"

#include <chrono>
#include <fstream>
#include <future>
#include <memory>
#include <thread>

#include <nlohmann/json.hpp>

namespace easybot {

namespace {

constexpr int kPluginId      = 35880; // bStats 插件 ID
constexpr int kFirstDelay    = 60;    // 首次上报延迟（秒）
constexpr int kIntervalDelay = 1800;  // 后续上报间隔（秒）

std::string makeUuid() {
    std::string bytes = utils::randomBytes(16);
    std::string hex;
    hex.reserve(32);
    for (unsigned char c : bytes) {
        static char const* digits = "0123456789abcdef";
        hex.push_back(digits[c >> 4]);
        hex.push_back(digits[c & 0x0F]);
    }
    return hex.substr(0, 8) + "-" + hex.substr(8, 4) + "-" + hex.substr(12, 4) + "-" + hex.substr(16, 4) + "-"
         + hex.substr(20, 12);
}

void writeConfig(std::filesystem::path const& path, nlohmann::json const& json) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (stream) {
        stream << json.dump(2);
    }
}

// 在线人数需要在服务器线程读取
int playerCount() {
    try {
        auto promise = std::make_shared<std::promise<int>>();
        auto future  = promise->get_future();
        ll::thread::ServerThreadExecutor::getDefault().execute([promise] {
            int count = 0;
            try {
                if (auto level = ll::service::getLevel()) {
                    count = level->getActivePlayerCount();
                }
            } catch (...) {
            }
            try {
                promise->set_value(count);
            } catch (...) {
            }
        });
        if (future.wait_for(std::chrono::seconds(3)) == std::future_status::ready) {
            return future.get();
        }
    } catch (...) {
    }
    return 0;
}

} // namespace

void BStats::start(std::filesystem::path const& configDir) {
    std::error_code error;
    std::filesystem::create_directories(configDir, error);
    std::filesystem::path path = configDir / "bstats.json";

    nlohmann::json config = nlohmann::json::object();
    try {
        std::ifstream stream(path, std::ios::binary);
        if (stream) {
            auto parsed = nlohmann::json::parse(stream, nullptr, false);
            if (!parsed.is_discarded() && parsed.is_object()) {
                config = std::move(parsed);
            }
        }
    } catch (...) {
    }

    bool        enabled = config.value("enabled", true);
    std::string uuid    = config.value("serverUuid", std::string{});
    if (uuid.empty()) {
        uuid = makeUuid();
    }

    nlohmann::json output = nlohmann::json::object();
    output["enabled"]     = enabled;
    output["serverUuid"]  = uuid;
    writeConfig(path, output);

    if (!enabled) {
        return;
    }

    mStop = false;
    mThread = std::thread(&BStats::run, this, uuid);
}

void BStats::stop() {
    mStop = true;
    if (mThread.joinable()) {
        mThread.join();
    }
}

void BStats::run(std::string serverUuid) {
    int wait = kFirstDelay;
    while (!mStop) {
        for (int i = 0; i < wait && !mStop; ++i) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
        if (mStop) {
            break;
        }
        submit(serverUuid);
        wait = kIntervalDelay;
    }
}

void BStats::submit(std::string const& serverUuid) {
    try {
        int players = playerCount();

        std::string osVersion;
        try {
            osVersion = ll::sys_utils::getSystemVersion().to_string();
        } catch (...) {
        }

        std::string gameVersion;
        try {
            gameVersion = Common::getBuildInfo().mGameVersion;
        } catch (...) {
        }

        nlohmann::json body = nlohmann::json::object();
        body["serverUUID"]  = serverUuid;
        body["service"]     = nlohmann::json::object();
        body["service"]["id"]           = kPluginId;
        body["service"]["pluginVersion"] = EASYBOT_VERSION;
        body["service"]["customCharts"]  = nlohmann::json::array();
        body["osName"]                   = "Windows";
        body["osVersion"]                = osVersion.empty() ? "unknown" : osVersion;
        body["osArch"]                   = "amd64";
        body["coreCount"]                = static_cast<int>(std::thread::hardware_concurrency());
        body["playerAmount"]             = players;
        body["minecraftVersion"]         = gameVersion.empty() ? "Bedrock" : gameVersion;

        std::string response;
        http::postJson("bstats.org", "/api/v2/data/bukkit", body.dump(), response);
    } catch (...) {
    }
}

} // namespace easybot

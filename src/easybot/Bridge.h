#pragma once

#include <atomic>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include <nlohmann/json.hpp>

#include "easybot/WsClient.h"

namespace easybot {

struct PlayerInfo {
    std::string name;
    std::string uuid;
    std::string ip;
    bool        bedrock = true;
    std::string skinUrl;
};

class Bridge {
public:
    using LogFn    = std::function<void(int level, std::string const& message)>;
    using PacketFn = std::function<void(nlohmann::json const& packet)>;

    Bridge();
    ~Bridge();

    Bridge(Bridge const&)            = delete;
    Bridge& operator=(Bridge const&) = delete;

    void setLog(LogFn fn);
    void setPacketHandler(PacketFn fn);
    void setServerDescription(std::string description);
    void setDebug(bool debug);
    void setSyncSettings(int money, int mode);

    void start(std::string url, std::string token);
    void stop();
    void shutdown();
    void clearShutdown();
    void restart(std::string url, std::string token);

    [[nodiscard]] bool        ready() const { return mReady; }
    [[nodiscard]] int         syncMoney() const { return mSyncMoney; }
    [[nodiscard]] int         syncMode() const { return mSyncMode; }
    [[nodiscard]] std::string serverName() const;

    void reportPlayer(PlayerInfo const& info);
    void syncMessage(PlayerInfo const& info, std::string const& message, bool useCommand);
    void syncDeath(PlayerInfo const& info, std::string const& raw, std::string const& killer);
    void syncEnterExit(PlayerInfo const& info, bool enter);

    std::optional<nlohmann::json> login(PlayerInfo const& info);
    std::optional<nlohmann::json> getSocialAccount(std::string const& playerName);
    std::optional<nlohmann::json> startBind(std::string const& playerName);
    std::optional<nlohmann::json> queryBindStatus(std::string const& playerName);
    std::optional<nlohmann::json> confirmBind(std::string const& playerName, std::string const& code);

    bool send(nlohmann::json const& packet);

private:
    void onMessage(std::string message);
    void onHello(nlohmann::json const& hello);
    void onIdentifySuccess(nlohmann::json const& packet);
    void resolveCallback(nlohmann::json const& packet);
    void workerLoop();
    void workerLoopImpl();
    void heartbeatLoop();
    void heartbeatLoopImpl();
    void log(int level, std::string const& message) const;

    std::optional<nlohmann::json> request(nlohmann::json packet, int timeoutMs = 5000);

    mutable std::mutex mLogMutex;
    LogFn              mLog;
    PacketFn           mPacketHandler;

    WsClient    mWs;
    std::thread mWorker;
    std::thread mHeartbeat;
    std::recursive_mutex mLifecycleMutex;

    std::atomic<bool> mRunning{false};
    std::atomic<bool> mReady{false};
    std::atomic<bool> mShutdown{false};
    std::atomic<bool> mDebug{false};
    std::atomic<int>  mInterval{110};
    std::atomic<int>  mSyncMoney{0};
    std::atomic<int>  mSyncMode{0};

    mutable std::mutex mStateMutex;
    std::string        mUrl;
    std::string        mToken;
    std::string        mServerDescription = "Bedrock Dedicated Server";
    std::string        mServerName        = "Bedrock";

    std::mutex                                                       mCallbackMutex;
    std::map<std::string, std::shared_ptr<std::promise<nlohmann::json>>> mCallbacks;
};

} // namespace easybot

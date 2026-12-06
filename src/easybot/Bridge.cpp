#include "easybot/Bridge.h"

#include "easybot/Json.h"
#include "easybot/Utils.h"
#include "easybot/Version.h"

#include "ll/api/thread/ServerThreadExecutor.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <utility>

namespace easybot {

namespace {

std::int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()
    )
        .count();
}

nlohmann::json rawPlayer(PlayerInfo const& info) {
    nlohmann::json player = nlohmann::json::object();
    player["ip"]              = info.ip;
    player["player_name"]     = info.name;
    player["player_uuid"]     = info.uuid;
    player["player_name_raw"] = info.name;
    return player;
}

nlohmann::json fullPlayer(PlayerInfo const& info) {
    nlohmann::json player = nlohmann::json::object();
    player["player_name"] = info.name;
    player["player_uuid"] = info.uuid;
    player["ip"]          = info.ip;
    player["bedrock"]     = info.bedrock;
    player["skin_url"]    = info.skinUrl;
    return player;
}

nlohmann::json buildPacket(std::string const& operation) {
    nlohmann::json packet = nlohmann::json::object();
    packet["op"]          = 4;
    packet["callback_id"] = "";
    packet["exec_op"]     = operation;
    return packet;
}

} // namespace

Bridge::Bridge() = default;

Bridge::~Bridge() { stop(); }

void Bridge::setLog(LogFn fn) {
    std::lock_guard lock(mLogMutex);
    mLog = std::move(fn);
}

void Bridge::setPacketHandler(PacketFn fn) { mPacketHandler = std::move(fn); }

void Bridge::setServerDescription(std::string description) {
    std::lock_guard lock(mStateMutex);
    mServerDescription = std::move(description);
}

void Bridge::setDebug(bool debug) { mDebug = debug; }

void Bridge::setSyncSettings(int money, int mode) {
    mSyncMoney = money;
    mSyncMode  = mode;
}

std::string Bridge::serverName() const {
    std::lock_guard lock(mStateMutex);
    return mServerName;
}

void Bridge::log(int level, std::string const& message) const {
    LogFn fn;
    {
        std::lock_guard lock(mLogMutex);
        fn = mLog;
    }
    if (fn) {
        fn(level, message);
    }
}

bool Bridge::send(nlohmann::json const& packet) {
    if (!mWs.isOpen()) {
        return false;
    }
    try {
        return mWs.send(packet.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
    } catch (...) {
        return false;
    }
}

void Bridge::start(std::string url, std::string token) {
    std::lock_guard lock(mLifecycleMutex);
    if (mShutdown || mRunning) {
        return;
    }
    {
        std::lock_guard lock(mStateMutex);
        mUrl   = std::move(url);
        mToken = std::move(token);
    }
    mWs.setMessageHandler([this](std::string message) { onMessage(std::move(message)); });
    mRunning = true;
    try {
        mWorker    = std::thread(&Bridge::workerLoop, this);
        mHeartbeat = std::thread(&Bridge::heartbeatLoop, this);
    } catch (...) {
        mRunning = false;
        if (mWorker.joinable()) {
            mWorker.join();
        }
        if (mHeartbeat.joinable()) {
            mHeartbeat.join();
        }
        mWs.close();
        mReady = false;
        log(2, "启动连接线程失败");
    }
}

void Bridge::stop() {
    std::lock_guard lock(mLifecycleMutex);
    if (!mRunning.exchange(false)) {
        mWs.close();
        mReady = false;
        return;
    }
    mReady = false;
    if (mWorker.joinable()) {
        mWorker.join();
    }
    if (mHeartbeat.joinable()) {
        mHeartbeat.join();
    }
    mWs.close();
    mReady = false;
}

void Bridge::shutdown() {
    std::lock_guard lock(mLifecycleMutex);
    mShutdown = true;
    stop();
}

void Bridge::clearShutdown() { mShutdown = false; }

void Bridge::restart(std::string url, std::string token) {
    std::lock_guard lock(mLifecycleMutex);
    if (mShutdown) {
        return;
    }
    stop();
    start(std::move(url), std::move(token));
}

void Bridge::workerLoop() {
    while (mRunning) {
        try {
            workerLoopImpl();
        } catch (std::exception const& e) {
            log(2, std::string("连接线程异常: ") + e.what());
        } catch (...) {
            log(2, "连接线程异常");
        }
        if (mRunning) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
    }
}

void Bridge::workerLoopImpl() {
    int failures = 0;
    while (mRunning) {
        std::string url;
        {
            std::lock_guard lock(mStateMutex);
            url = mUrl;
        }

        if (failures % 12 == 0) {
            log(0, "正在连接 " + url);
        }
        std::string error;
        if (mWs.connect(url, error)) {
            failures = 0;
            log(0, "WebSocket 已连接");
            while (mRunning && mWs.isOpen()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }
            mReady = false;
            mWs.close();
            if (mRunning) {
                log(1, "与 EasyBot 的连接已断开");
            }
        } else {
            if (failures % 12 == 0) {
                log(1, "连接失败: " + error);
            }
            ++failures;
        }

        for (int i = 0; i < 50 && mRunning; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
}

void Bridge::heartbeatLoop() {
    while (mRunning) {
        try {
            heartbeatLoopImpl();
        } catch (std::exception const& e) {
            log(2, std::string("心跳线程异常: ") + e.what());
        } catch (...) {
            log(2, "心跳线程异常");
        }
        if (mRunning) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
    }
}

void Bridge::heartbeatLoopImpl() {
    int elapsed   = 0;
    int pingTicks = 0;
    while (mRunning) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        if (!mRunning) {
            break;
        }
        ++elapsed;
        ++pingTicks;

        if (mReady) {
            auto idle = std::chrono::duration_cast<std::chrono::seconds>(
                            std::chrono::milliseconds(nowMs() - mWs.lastActiveMs())
            )
                            .count();
            if (idle >= 60) {
                log(1, "连接超过 " + std::to_string(idle) + " 秒无响应,准备重连");
                mReady = false;
                mWs.close();
            } else if (pingTicks >= 15) {
                pingTicks = 0;
                mWs.ping();
            }
        }

        if (mReady && elapsed >= mInterval.load()) {
            elapsed = 0;
            nlohmann::json beat = nlohmann::json::object();
            beat["op"]          = 2;
            send(beat);
        }
    }
}

void Bridge::onMessage(std::string message) {
    if (mDebug) {
        log(3, "收到: " + message);
    }

    auto packet = nlohmann::json::parse(message, nullptr, false);
    if (packet.is_discarded() || !packet.is_object()) {
        return;
    }

    int op = jsonInt(packet, "op", -1);
    // 0 Hello / 1 Identify / 2 心跳 / 3 成功 / 4 数据 / 5 回调
    if (op == 0) {
        onHello(packet);
        return;
    }
    if (op == 3) {
        onIdentifySuccess(packet);
        return;
    }
    if (op == 5) {
        resolveCallback(packet);
        return;
    }
    if (op == 4) {
        try {
            ll::thread::ServerThreadExecutor::getDefault().execute([this, packet] {
                try {
                    if (mPacketHandler) {
                        mPacketHandler(packet);
                    }
                } catch (std::exception const& e) {
                    log(2, std::string("处理数据包异常: ") + e.what());
                }
            });
        } catch (...) {
        }
    }
}

void Bridge::onHello(nlohmann::json const& hello) {
    mInterval = std::max(10, jsonInt(hello, "interval", 120) - 10);
    log(0, "已连接到 EasyBot 主程序");
    log(0, "主程序版本: " + jsonStr(hello, "version", "未知") + " 系统: " + jsonStr(hello, "system", "未知"));

    nlohmann::json identify = nlohmann::json::object();
    identify["op"] = 1;
    {
        std::lock_guard lock(mStateMutex);
        identify["token"]              = mToken;
        identify["plugin_version"]     = EASYBOT_VERSION;
        identify["server_description"] = mServerDescription;
    }
    send(identify);
}

void Bridge::onIdentifySuccess(nlohmann::json const& packet) {
    {
        std::lock_guard lock(mStateMutex);
        mServerName = jsonStr(packet, "server_name", "Bedrock");
    }
    mReady = true;
    log(0, "身份验证成功,服务器名: " + serverName());

    nlohmann::json sync = buildPacket("NEED_SYNC_SETTING");
    send(sync);

    nlohmann::json beat = nlohmann::json::object();
    beat["op"]          = 2;
    send(beat);
}

void Bridge::resolveCallback(nlohmann::json const& packet) {
    std::string id = jsonStr(packet, "callback_id");
    if (id.empty()) {
        return;
    }
    std::shared_ptr<std::promise<nlohmann::json>> promise;
    {
        std::lock_guard lock(mCallbackMutex);
        auto            it = mCallbacks.find(id);
        if (it == mCallbacks.end()) {
            return;
        }
        promise = it->second;
        mCallbacks.erase(it);
    }
    try {
        promise->set_value(packet);
    } catch (...) {
    }
}

std::optional<nlohmann::json> Bridge::request(nlohmann::json packet, int timeoutMs) {
    if (!mReady || !mWs.isOpen()) {
        return std::nullopt;
    }

    std::string id = utils::randomHex(16);
    packet["callback_id"] = id;

    auto promise = std::make_shared<std::promise<nlohmann::json>>();
    auto future  = promise->get_future();
    {
        std::lock_guard lock(mCallbackMutex);
        mCallbacks[id] = promise;
    }

    if (!send(packet)) {
        std::lock_guard lock(mCallbackMutex);
        mCallbacks.erase(id);
        return std::nullopt;
    }

    if (future.wait_for(std::chrono::milliseconds(timeoutMs)) != std::future_status::ready) {
        std::lock_guard lock(mCallbackMutex);
        mCallbacks.erase(id);
        return std::nullopt;
    }

    try {
        return future.get();
    } catch (...) {
        return std::nullopt;
    }
}

void Bridge::reportPlayer(PlayerInfo const& info) {
    nlohmann::json packet = buildPacket("REPORT_PLAYER");
    packet["player_name"] = info.name;
    packet["player_uuid"] = info.uuid;
    packet["player_ip"]   = info.ip;
    send(packet);
}

std::optional<nlohmann::json> Bridge::login(PlayerInfo const& info) {
    nlohmann::json packet = buildPacket("PLAYER_JOIN");
    packet["player"]      = fullPlayer(info);
    return request(std::move(packet));
}

void Bridge::syncMessage(PlayerInfo const& info, std::string const& message, bool useCommand) {
    nlohmann::json packet = buildPacket("SYNC_MESSAGE");
    packet["player"]      = rawPlayer(info);
    packet["message"]     = message;
    packet["use_command"] = useCommand;
    send(packet);
}

void Bridge::syncDeath(PlayerInfo const& info, std::string const& raw, std::string const& killer) {
    nlohmann::json packet = buildPacket("SYNC_DEATH_MESSAGE");
    packet["player"]      = rawPlayer(info);
    packet["raw"]         = raw;
    packet["killer"]      = killer;
    send(packet);
}

void Bridge::syncEnterExit(PlayerInfo const& info, bool enter) {
    nlohmann::json packet = buildPacket("SYNC_ENTER_EXIT_MESSAGE");
    packet["player"]      = rawPlayer(info);
    packet["is_enter"]    = enter;
    send(packet);
}

std::optional<nlohmann::json> Bridge::getSocialAccount(std::string const& playerName) {
    nlohmann::json packet = buildPacket("GET_SOCIAL_ACCOUNT");
    packet["player_name"] = playerName;
    return request(std::move(packet));
}

std::optional<nlohmann::json> Bridge::startBind(std::string const& playerName) {
    nlohmann::json packet = buildPacket("START_BIND");
    packet["player_name"] = playerName;
    return request(std::move(packet));
}

std::optional<nlohmann::json> Bridge::queryBindStatus(std::string const& playerName) {
    nlohmann::json packet = buildPacket("QUERY_BIND_STATUS");
    packet["player_name"] = playerName;
    return request(std::move(packet));
}

std::optional<nlohmann::json> Bridge::confirmBind(std::string const& playerName, std::string const& code) {
    nlohmann::json packet = buildPacket("CONFIRM_BIND");
    packet["player_name"] = playerName;
    packet["code"]        = code;
    return request(std::move(packet));
}

} // namespace easybot

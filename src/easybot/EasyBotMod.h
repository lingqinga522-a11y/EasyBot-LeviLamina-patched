#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_set>
#include <nlohmann/json.hpp>

#include "ll/api/mod/NativeMod.h"

#include "mc/server/commands/CommandRawText.h"

#include "easybot/BStats.h"
#include "easybot/Bridge.h"
#include "easybot/Config.h"
#include "easybot/Lang.h"
#include "easybot/Utils.h"

class Player;

namespace easybot {

struct EsayCommandParam {
    CommandRawText message;
};

struct ConfirmCommandParam {
    std::string code;
};

struct ConfigViewCommandParam {
    std::string key;
};

struct ConfigSetCommandParam {
    std::string key;
    int         seconds = 0;
};

class EasyBotMod {
public:
    static EasyBotMod& getInstance();

    EasyBotMod() : mSelf(*ll::mod::NativeMod::current()) {}

    [[nodiscard]] ll::mod::NativeMod& getSelf() const { return mSelf; }

    bool load();
    bool enable();
    bool disable();

    [[nodiscard]] Config const& config() const { return mConfig; }
    [[nodiscard]] Bridge&       bridge() { return mBridge; }
    [[nodiscard]] VanillaLang&  lang() { return mLang; }
    [[nodiscard]] std::filesystem::path const& configPath() const { return mConfigPath; }
    [[nodiscard]] bool configured() const {
        return !mConfig.service.url.empty() && !mConfig.service.token.empty();
    }

    void reloadConfig();

    [[nodiscard]] PlayerInfo makeInfo(Player& player) const;
    [[nodiscard]] bool       isFakePlayer(Player& player) const;
    void                     sendTo(std::string const& playerName, std::string const& message);
    void                     broadcast(std::string const& message);
    void                     kickPlayer(std::string const& playerName, std::string const& message);
    void                     runConsoleCommand(std::string const& command);
    std::string              runCommandCapture(std::string const& command);
    void                     notifyAt(std::string const& playerName);
    void                     beginBind(std::string const& playerName, bool force);
    void                     queryBindStatusToPlayer(std::string const& playerName);
    void                     handlePacket(nlohmann::json const& packet);

    [[nodiscard]] bool commandEnabled(char const* name) const;
    [[nodiscard]] int  cooldownValue(std::string const& key) const;
    bool               setCooldownValue(std::string const& key, int seconds);
    [[nodiscard]] std::string outgoingFilterReason(PlayerInfo const& info, std::string const& message) const;
    [[nodiscard]] bool        incomingBlocked(std::string const& text) const;
    [[nodiscard]] Cooldown&   joinCooldown() { return mJoinCooldown; }
    [[nodiscard]] Cooldown&   quitCooldown() { return mQuitCooldown; }
    [[nodiscard]] Cooldown&   deathCooldown() { return mDeathCooldown; }

    void                         onServerTick();
    [[nodiscard]] double         tps() const { return mTps; }
    [[nodiscard]] double         msp() const { return mMsp; }
    [[nodiscard]] long long      uptimeSeconds() const;

    void saveConfigFile();
    void markJoined(std::string const& uuid);
    [[nodiscard]] bool consumeJoined(std::string const& uuid);

private:
    void loadConfigFile();
    void loadVanillaLang();
    void checkUpdate();
    void registerEvents();
    void registerCommands();
    void registerCommandHandles();

    ll::mod::NativeMod&          mSelf;
    Config                       mConfig;
    Bridge                       mBridge;
    BStats                       mBStats;
    VanillaLang                  mLang;
    std::filesystem::path        mConfigPath;
    std::atomic<double>          mTps{20.0};
    std::atomic<double>          mMsp{50.0};
    std::atomic<std::int64_t>    mLastTickMs{0};
    std::chrono::steady_clock::time_point mStartTime;
    Cooldown                     mJoinCooldown;
    Cooldown                     mQuitCooldown;
    Cooldown                     mDeathCooldown;
    std::mutex                   mJoinedMutex;
    std::unordered_set<std::string> mJoined;
};

} // namespace easybot

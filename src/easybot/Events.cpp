#include "easybot/EasyBotMod.h"

#include "easybot/Json.h"
#include "easybot/Placeholders.h"
#include "easybot/Utils.h"
#include "easybot/Version.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerChatEvent.h"
#include "ll/api/event/player/PlayerConnectEvent.h"
#include "ll/api/event/player/PlayerDieEvent.h"
#include "ll/api/event/player/PlayerDisconnectEvent.h"
#include "ll/api/event/player/PlayerJoinEvent.h"
#include "ll/api/event/world/ServerLevelTickEvent.h"
#include "ll/api/service/Bedrock.h"

#include "mc/world/actor/ActorDamageSource.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include <exception>
#include <set>
#include <thread>
#include <utility>

namespace easybot {

void EasyBotMod::registerEvents() {
    auto& bus = ll::event::EventBus::getInstance();

    bus.emplaceListener<ll::event::world::ServerLevelTickEvent>([](ll::event::world::ServerLevelTickEvent&) {
        EasyBotMod::getInstance().onServerTick();
    });

    bus.emplaceListener<ll::event::player::PlayerConnectEvent>([](ll::event::player::PlayerConnectEvent& event) {
        auto& mod = EasyBotMod::getInstance();
        if (!mod.configured()) {
            return;
        }
        if (!mod.config().service.ignore_error && !mod.bridge().ready()) {
            try {
                static_cast<Player&>(event.self()).disconnect(utils::colorize(mod.config().message.offline_kick));
            } catch (...) {
            }
            event.cancel();
        }
    });

    bus.emplaceListener<ll::event::player::PlayerJoinEvent>([](ll::event::player::PlayerJoinEvent& event) {
        auto& mod    = EasyBotMod::getInstance();
        if (!mod.configured()) {
            return;
        }
        if (mod.isFakePlayer(event.self())) {
            return;
        }
        auto  info   = mod.makeInfo(event.self());
        auto  config = mod.config();

        bool        ignoreError = config.service.ignore_error;
        std::string kickMessage = config.message.offline_kick;
        bool        skipJoin    = config.skip_options.skip_join;
        int         joinSeconds = config.sync.join_cooldown_seconds;

        std::thread([info, ignoreError, kickMessage, skipJoin, joinSeconds] {
            auto& mod    = EasyBotMod::getInstance();
            auto  result = mod.bridge().login(info);
            if (result) {
                if (jsonBool(*result, "kick", false)) {
                    mod.kickPlayer(info.name, jsonStr(*result, "kick_message", kickMessage));
                    return;
                }
            } else if (!ignoreError) {
                mod.kickPlayer(info.name, kickMessage);
                return;
            }
            mod.markJoined(info.uuid);
            if (!skipJoin && mod.joinCooldown().allow(info.uuid, joinSeconds)) {
                mod.bridge().syncEnterExit(info, true);
            }
            mod.bridge().reportPlayer(info);
        }).detach();
    });

    bus.emplaceListener<ll::event::player::PlayerDisconnectEvent>(
        [](ll::event::player::PlayerDisconnectEvent& event) {
            auto& mod = EasyBotMod::getInstance();
            if (mod.isFakePlayer(event.self())) {
                return;
            }
            auto  info   = mod.makeInfo(event.self());
            auto  config = mod.config();
            if (!mod.consumeJoined(info.uuid)) {
                return;
            }
            if (config.skip_options.skip_quit) {
                return;
            }
            if (!mod.quitCooldown().allow(info.uuid, config.sync.quit_cooldown_seconds)) {
                return;
            }
            mod.bridge().syncEnterExit(info, false);
        }
    );

    bus.emplaceListener<ll::event::player::PlayerChatEvent>(
        [](ll::event::player::PlayerChatEvent& event) {
            auto& mod    = EasyBotMod::getInstance();
            auto  config = mod.config();
            if (event.isCancelled() || config.skip_options.skip_chat || mod.isFakePlayer(event.self())) {
                return;
            }
            if (event.message().empty()) {
                return;
            }
            auto info = mod.makeInfo(event.self());
            if (!mod.outgoingFilterReason(info, event.message()).empty()) {
                return;
            }
            mod.bridge().syncMessage(info, event.message(), false);
        },
        ll::event::EventPriority::Lowest
    );

    bus.emplaceListener<ll::event::player::PlayerDieEvent>([](ll::event::player::PlayerDieEvent& event) {
        auto& mod = EasyBotMod::getInstance();
        if (mod.config().skip_options.skip_death || mod.isFakePlayer(event.self())) {
            return;
        }

        auto& player = event.self();
        auto  info   = mod.makeInfo(player);

        std::string message;
        try {
            auto result = event.source().getDeathMessage(player.getRealName(), &player);
            message     = result.first;
            if (!message.empty() && message.rfind("death.", 0) == 0) {
                auto translated = mod.lang().translate(message, result.second);
                if (!translated.empty()) {
                    message = utils::stripColorCodes(translated);
                }
            }
        } catch (...) {
        }
        if (message.empty() || message.rfind("death.", 0) == 0) {
            message = player.getRealName() + " 死了";
        }

        std::string killer = "一股神秘的力量";
        try {
            if (event.source().isEntitySource()) {
                if (auto level = ll::service::getLevel()) {
                    if (auto* entity = level->fetchEntity(event.source().getDamagingEntityUniqueID(), false)) {
                        killer = entity->getNameTag();
                    }
                }
            }
        } catch (...) {
        }

        auto const& config = mod.config();
        std::string key = info.uuid + "|" + std::to_string(static_cast<int>(event.source().getEntityType()));
        if (!mod.deathCooldown().allow(key, config.sync.death_cooldown_seconds)) {
            return;
        }
        mod.bridge().syncDeath(info, message, killer);
    });
}

void EasyBotMod::handlePacket(nlohmann::json const& packet) {
    if (!mBridge.ready()) {
        return;
    }
    std::string operation = jsonStr(packet, "exec_op");

    nlohmann::json callback = nlohmann::json::object();
    callback["op"]          = 5;
    callback["callback_id"] = jsonStr(packet, "callback_id");
    callback["exec_op"]     = operation;

    if (operation == "GET_SERVER_INFO") {
        callback["server_name"]         = mBridge.serverName();
        callback["server_version"]      = "Bedrock Dedicated Server";
        callback["plugin_version"]      = EASYBOT_VERSION;
        callback["is_papi_supported"]   = false;
        callback["is_command_supported"] = true;
        callback["has_geyser"]          = false;
        callback["is_online_mode"]      = false;
    } else if (operation == "SEND_TO_CHAT") {
        std::string text;
        std::string rendered;
        std::set<std::string> atNames;

        auto extra = packet.find("extra");
        if (extra != packet.end() && extra->is_array() && !extra->empty()) {
            for (auto const& segment : *extra) {
                if (!segment.is_object()) {
                    continue;
                }
                switch (jsonInt(segment, "type", 0)) {
                case 2:
                    rendered += jsonStr(segment, "text");
                    break;
                case 3: {
                    std::string summary = jsonStr(segment, "summary");
                    std::string url     = jsonStr(segment, "url");
                    if (!summary.empty()) {
                        rendered += "[图片:" + summary + "]";
                    } else if (mConfig.sync.chat_image_support) {
                        rendered += "[图片]";
                    } else {
                        rendered += "[图片:" + url + "]";
                    }
                    break;
                }
                case 4: {
                    std::string userId = jsonStr(segment, "at_user_id");
                    if (userId == "0") {
                        rendered += "@全体成员";
                        break;
                    }
                    std::string shown;
                    auto        names = segment.find("at_player_names");
                    if (names != segment.end() && names->is_array()) {
                        for (auto const& name : *names) {
                            if (name.is_string()) {
                                std::string value = name.get<std::string>();
                                atNames.insert(value);
                                if (shown.empty()) {
                                    shown = value;
                                }
                            }
                        }
                    }
                    if (shown.empty()) {
                        shown = jsonStr(segment, "at_user_name", userId);
                    }
                    rendered += "@" + shown;
                    break;
                }
                case 5:
                    rendered += "[" + jsonStr(segment, "file_name", "文件") + "]";
                    break;
                case 6:
                    rendered += "[回复]";
                    break;
                case 7:
                    rendered += "[" + jsonStr(segment, "display_name", "表情") + "]";
                    break;
                default:
                    break;
                }
            }
        }
        if (rendered.empty()) {
            rendered = jsonStr(packet, "text");
        }
        text = rendered;
        std::string rawText = jsonStr(packet, "text");
        bool        blocked = incomingBlocked(text);
        if (!blocked && rawText != text) {
            blocked = incomingBlocked(rawText);
        }

        if (!blocked) {
            broadcast(text);

            if (mConfig.event.on_at.enable) {
                if (mConfig.event.on_at.find) {
                    auto level = ll::service::getLevel();
                    if (level) {
                        level->forEachPlayer([&](Player const& player) {
                            if (player.isSimulated()) {
                                return true;
                            }
                            std::string name = player.getRealName();
                            if (!name.empty() && text.find(name) != std::string::npos) {
                                atNames.insert(name);
                            }
                            return true;
                        });
                    }
                }
                for (auto const& name : atNames) {
                    notifyAt(name);
                }
            }
        }
    } else if (operation == "BIND_SUCCESS_NOTIFY") {
        std::string playerName  = jsonStr(packet, "player_name");
        std::string accountId   = jsonStr(packet, "account_id");
        std::string accountName = jsonStr(packet, "account_name");

        std::string message = mConfig.message.bind_success;
        message             = utils::replaceAll(message, "#account", accountId);
        message             = utils::replaceAll(message, "#name", accountName);
        sendTo(playerName, message);

        if (mConfig.event.enable_success_event) {
            for (std::string command : mConfig.event.bind_success) {
                command = utils::replaceAll(command, "$player", playerName);
                command = utils::replaceAll(command, "$account", accountId);
                command = utils::replaceAll(command, "$name", accountName);
                command = utils::colorize(command);
                runConsoleCommand(command);
            }
        }
    } else if (operation == "UN_BIND_NOTIFY") {
        kickPlayer(jsonStr(packet, "player_name"), jsonStr(packet, "kick_message", "§c你的账号已解绑"));
    } else if (operation == "CROSS_BIND_NOTIFY") {
        std::string message = mConfig.message.cross_bind;
        message             = utils::replaceAll(message, "#code", jsonStr(packet, "code"));
        message             = utils::replaceAll(message, "#platform", jsonStr(packet, "target_platform"));
        message             = utils::replaceAll(message, "#origin", jsonStr(packet, "origin_platform"));
        sendTo(jsonStr(packet, "player_name"), message);
    } else if (operation == "RUN_COMMAND") {
        try {
            callback["success"] = true;
            callback["text"]    = runCommandCapture(jsonStr(packet, "command"));
        } catch (std::exception const& e) {
            callback["success"] = false;
            callback["text"]    = e.what();
        }
    } else if (operation == "PLACEHOLDER_API_QUERY") {
        callback["success"] = true;
        // 兼容两种调用：player_name（模板默认）与 player_id（名字/XUID/UUID）
        std::string ctx = jsonStr(packet, "player_name");
        if (ctx.empty()) {
            ctx = jsonStr(packet, "player_id");
        }
        callback["text"] = resolvePlaceholders(jsonStr(packet, "query_text"), ctx);
    } else if (operation == "PLAYER_LIST") {
        nlohmann::json list = nlohmann::json::array();
        auto           level = ll::service::getLevel();
        if (level) {
            level->forEachPlayer([&list](Player const& player) {
                if (player.isSimulated()) {
                    return true;
                }
                nlohmann::json entry = nlohmann::json::object();
                entry["player_name"] = player.getRealName();
                entry["player_uuid"] = player.getUuid().asString();
                entry["ip"]          = utils::stripPort(player.getIPAndPort());
                entry["bedrock"]     = true;
                entry["skin_url"]    = "";
                list.push_back(std::move(entry));
                return true;
            });
        }
        callback["list"] = std::move(list);
    } else if (operation == "MODULE_INSTALLED") {
        callback["installed"] = false;
    } else if (operation == "MODULE_ENABLED") {
        callback["enabled"] = false;
    } else if (operation == "IS_AUTHENTICATED") {
        callback["authenticated"] = false;
    } else if (operation == "SYNC_SETTINGS_UPDATED") {
        mBridge.setSyncSettings(jsonInt(packet, "sync_money", 0), jsonInt(packet, "sync_mode", 0));
    } else if (operation == "GET_PLAYER_SKIN") {
        callback["message"] = "not found";
        callback["result"]  = 2;
    } else if (operation == "READ_NBT_DATA") {
        callback["message"] = "unsupported";
        callback["result"]  = 0;
    } else if (operation == "GET_EXTENSIONS") {
        callback["extensions"] = nlohmann::json::object();
    } else if (operation == "INSTALLED_PLUGIN") {
        callback["plugins"] = nlohmann::json::object();
    } else if (operation == "RPC_CALL") {
        callback["error"]         = true;
        callback["error_message"] = "基岩版不支持 RPC";
        callback["result"]        = nlohmann::json::object();
    }

    mBridge.send(callback);
}

} // namespace easybot

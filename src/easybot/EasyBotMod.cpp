#include "easybot/EasyBotMod.h"

#include "easybot/Json.h"
#include "easybot/UpdateChecker.h"
#include "easybot/Utils.h"
#include "easybot/Version.h"

#include "ll/api/Config.h"
#include "ll/api/command/CommandHandle.h"
#include "ll/api/command/CommandRegistrar.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/command/ServerCommandRegisterEvent.h"
#include "ll/api/mod/RegisterHelper.h"
#include "ll/api/service/Bedrock.h"
#include "ll/api/thread/ServerThreadExecutor.h"

#include "mc/server/commands/CommandOrigin.h"
#include "mc/server/commands/CommandOutput.h"
#include "mc/server/commands/CommandPermissionLevel.h"
#include "mc/server/commands/ServerCommandOrigin.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include <exception>
#include <system_error>
#include <thread>

namespace easybot {

namespace {

Player* originPlayer(CommandOrigin const& origin) {
    auto* entity = origin.getEntity();
    if (entity != nullptr && entity->isPlayer()) {
        return static_cast<Player*>(entity);
    }
    return nullptr;
}

template <class Rule>
std::string filterRuleReason(Rule const& rule, std::string const& message) {
    std::string plain = utils::stripColorCodes(message);
    if (rule.max_length > 0 && utils::utf8Length(plain) > static_cast<std::size_t>(rule.max_length)) {
        return "消息超过转发长度限制";
    }
    std::string lower = utils::toLowerAscii(plain);
    for (auto const& keyword : rule.blocked_keywords) {
        if (!keyword.empty() && lower.find(utils::toLowerAscii(keyword)) != std::string::npos) {
            return "消息包含禁止转发的关键词";
        }
    }
    return {};
}

bool equalsIgnoreCase(std::string const& left, std::string const& right) {
    return utils::toLowerAscii(left) == utils::toLowerAscii(right);
}

void safeExecute(std::string const& command) {
    if (command.empty()) {
        return;
    }
    auto level = ll::service::getLevel();
    if (!level) {
        return;
    }
    ServerCommandOrigin origin("EasyBot", level->asServer(), CommandPermissionLevel::Owner, 0);
    ll::command::CommandRegistrar::getInstance(false).executeCommand(command, origin);
}

} // namespace

EasyBotMod& EasyBotMod::getInstance() {
    static EasyBotMod instance;
    return instance;
}

bool EasyBotMod::load() {
    loadConfigFile();
    return true;
}

void EasyBotMod::loadConfigFile() {
    mConfigPath = getSelf().getConfigDir() / "config.json";
    std::error_code error;
    std::filesystem::create_directories(mConfigPath.parent_path(), error);

    auto resetConfig = [&](std::string const& reason) {
        std::error_code copyError;
        std::filesystem::copy_file(
            mConfigPath,
            mConfigPath.string() + ".bak",
            std::filesystem::copy_options::overwrite_existing,
            copyError
        );
        mConfig = Config{};
        try {
            ll::config::saveConfig(mConfig, mConfigPath);
        } catch (...) {
        }
        getSelf().getLogger().error("已备份并重置为默认配置: {}", reason);
    };

    try {
        bool upToDate = ll::config::loadConfig(mConfig, mConfigPath);
        if (!upToDate) {
            ll::config::saveConfig(mConfig, mConfigPath);
        }
    } catch (std::exception const& e) {
        resetConfig(e.what());
    } catch (...) {
        resetConfig("未知错误");
    }
}

bool EasyBotMod::enable() {
    auto& logger = getSelf().getLogger();
    mStartTime   = std::chrono::steady_clock::now();    logger.info("EasyBot-LeviLamina v{} 作者: {}", std::string(EASYBOT_VERSION), std::string(EASYBOT_AUTHOR));

    mBridge.setLog([this](int level, std::string const& message) {
        auto& log = getSelf().getLogger();
        switch (level) {
        case 1:
            log.warn("{}", message);
            break;
        case 2:
            log.error("{}", message);
            break;
        case 3:
            log.debug("{}", message);
            break;
        default:
            log.info("{}", message);
        }
    });
    mBridge.setDebug(mConfig.debug);
    mBridge.setServerDescription("Bedrock Dedicated Server");
    mBridge.setPacketHandler([this](nlohmann::json const& packet) { handlePacket(packet); });

    registerEvents();
    registerCommands();
    mBridge.clearShutdown();
    loadVanillaLang();
    checkUpdate();
    mBStats.start(getSelf().getConfigDir());

    if (mConfig.service.token.empty() || mConfig.service.url.empty()) {
        logger.warn("service.url 或 service.token 为空,暂不连接 EasyBot");
        logger.warn("请编辑配置文件后执行 /easybot reload: {}", mConfigPath.string());
        return true;
    }

    mBridge.start(mConfig.service.url, mConfig.service.token);

    logger.info("已启动,服务地址: {}", mConfig.service.url);
    return true;
}

bool EasyBotMod::disable() {
    mBStats.stop();
    mBridge.shutdown();
    getSelf().getLogger().info("EasyBot 已停止");
    return true;
}

void EasyBotMod::loadVanillaLang() {
    std::filesystem::path root = getSelf().getModDir().parent_path().parent_path();
    std::thread([this, root] {
        try {
            mLang.load(root);
        } catch (...) {
        }
        auto& log = getSelf().getLogger();
        if (mLang.loaded()) {
            log.info("已加载 BDS 原版语言文件,死亡消息将翻译为本地语言");
        } else {
            log.warn("未找到 BDS 原版语言文件(resource_packs/*/texts/*.lang),死亡消息使用兜底文案");
        }
    }).detach();
}

void EasyBotMod::onServerTick() {
    auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now().time_since_epoch()
    )
                   .count();
    auto last = mLastTickMs.exchange(now);
    if (last <= 0) {
        return;
    }
    double delta = static_cast<double>(now - last);
    if (delta <= 0 || delta > 5000) {
        return;
    }
    double msp = mMsp.load() * 0.9 + delta * 0.1;
    mMsp       = msp;
    double tps = msp >= 50.0 ? 1000.0 / msp : 20.0;
    if (tps > 20.0) {
        tps = 20.0;
    }
    mTps = tps;
}

long long EasyBotMod::uptimeSeconds() const {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - mStartTime).count();
}

void EasyBotMod::checkUpdate() {
    if (!mConfig.service.update_notify) {
        return;
    }
    std::thread([] {
        auto  info = UpdateChecker::check(EASYBOT_REPO, EASYBOT_VERSION);
        auto& log  = EasyBotMod::getInstance().getSelf().getLogger();
        if (!info.checked) {
            log.debug("更新检测失败,无法访问 GitHub API");
            return;
        }
        if (info.latest.empty()) {
            return;
        }
        if (info.hasUpdate) {
            log.warn("发现新版本 {} (当前 {}),下载: {}", info.latest, EASYBOT_VERSION, info.url);
        } else {
            log.info("当前已是最新版本 {}", EASYBOT_VERSION);
        }
    }).detach();
}

void EasyBotMod::reloadConfig() {
    loadConfigFile();
    mBridge.setDebug(mConfig.debug);
    mBridge.setServerDescription("Bedrock Dedicated Server");
    loadVanillaLang();

    std::string url   = mConfig.service.url;
    std::string token = mConfig.service.token;
    std::thread([url, token] {
        auto& mod = EasyBotMod::getInstance();
        if (token.empty() || url.empty()) {
            mod.bridge().stop();
            mod.getSelf().getLogger().error("service.url 或 service.token 为空,连接已停止");
            mod.getSelf().getLogger().error("请编辑配置文件后再次执行 /easybot reload: {}", mod.configPath().string());
            return;
        }
        mod.bridge().restart(url, token);
    }).detach();
}

void EasyBotMod::markJoined(std::string const& uuid) {
    if (uuid.empty()) {
        return;
    }
    std::lock_guard lock(mJoinedMutex);
    mJoined.insert(uuid);
}

bool EasyBotMod::consumeJoined(std::string const& uuid) {
    std::lock_guard lock(mJoinedMutex);
    return mJoined.erase(uuid) > 0;
}

bool EasyBotMod::isFakePlayer(Player& player) const {
    try {
        return player.isSimulated();
    } catch (...) {
        return false;
    }
}

PlayerInfo EasyBotMod::makeInfo(Player& player) const {
    PlayerInfo info;
    try {
        info.name = player.getRealName();
        info.uuid = player.getUuid().asString();
        info.ip   = utils::stripPort(player.getIPAndPort());
    } catch (...) {
    }
    return info;
}

void EasyBotMod::sendTo(std::string const& playerName, std::string const& message) {
    std::string text = utils::colorize(message);
    try {
        ll::thread::ServerThreadExecutor::getDefault().execute([playerName, text] {
            auto level = ll::service::getLevel();
            if (!level) {
                return;
            }
            if (auto* player = level->getPlayer(playerName)) {
                player->sendMessage(text);
            }
        });
    } catch (...) {
    }
}

void EasyBotMod::broadcast(std::string const& message) {
    auto level = ll::service::getLevel();
    if (!level) {
        return;
    }
    level->forEachPlayer([&message](Player const& player) {
        if (!player.isSimulated()) {
            player.sendMessage(message);
        }
        return true;
    });
}

void EasyBotMod::kickPlayer(std::string const& playerName, std::string const& message) {
    std::string text = utils::colorize(message);
    try {
        ll::thread::ServerThreadExecutor::getDefault().execute([playerName, text] {
            auto level = ll::service::getLevel();
            if (!level) {
                return;
            }
            if (auto* player = level->getPlayer(playerName)) {
                player->disconnect(text);
            }
        });
    } catch (...) {
    }
}

void EasyBotMod::runConsoleCommand(std::string const& command) {
    safeExecute(command);
}

std::string EasyBotMod::runCommandCapture(std::string const& command) {
    if (command.empty()) {
        return "命令为空";
    }
    std::string line = command.front() == '/' ? command.substr(1) : command;

    auto level = ll::service::getLevel();
    if (!level) {
        return "服务器未就绪";
    }

    ServerCommandOrigin origin("EasyBot", level->asServer(), CommandPermissionLevel::Owner, 0);
    auto               output = ll::command::CommandRegistrar::getInstance(false).executeCommand(line, origin);

    std::string text;
    for (auto const& message : output.mMessages) {
        std::string line;
        try {
            line = message.getUserMessage();
        } catch (...) {
        }
        if (line.empty()) {
            line = message.mMessageId;
        }
        if (line.empty()) {
            continue;
        }
        line = utils::stripColorCodes(line);
        if (!text.empty()) {
            text += '\n';
        }
        text += line;
    }
    return text.empty() ? "命令已执行" : text;
}

void EasyBotMod::saveConfigFile() {
    try {
        ll::config::saveConfig(mConfig, mConfigPath);
    } catch (std::exception const& e) {
        getSelf().getLogger().error("保存配置失败: {}", e.what());
    } catch (...) {
        getSelf().getLogger().error("保存配置失败");
    }
}

bool EasyBotMod::commandEnabled(char const* name) const {
    std::string key       = name;
    auto const& enabled   = mConfig.command.enabled;
    if (key == "help") return enabled.help;
    if (key == "bind") return enabled.bind;
    if (key == "confirm") return enabled.confirm;
    if (key == "status") return enabled.status;
    if (key == "reload") return enabled.reload;
    if (key == "config") return enabled.config;
    if (key == "esay") return enabled.esay;
    return true;
}

int EasyBotMod::cooldownValue(std::string const& key) const {
    if (key == "sync.join_cooldown_seconds") return mConfig.sync.join_cooldown_seconds;
    if (key == "sync.quit_cooldown_seconds") return mConfig.sync.quit_cooldown_seconds;
    if (key == "sync.death_cooldown_seconds") return mConfig.sync.death_cooldown_seconds;
    return 0;
}

bool EasyBotMod::setCooldownValue(std::string const& key, int seconds) {
    if (key == "sync.join_cooldown_seconds") {
        mConfig.sync.join_cooldown_seconds = seconds;
    } else if (key == "sync.quit_cooldown_seconds") {
        mConfig.sync.quit_cooldown_seconds = seconds;
    } else if (key == "sync.death_cooldown_seconds") {
        mConfig.sync.death_cooldown_seconds = seconds;
    } else {
        return false;
    }
    saveConfigFile();
    return true;
}

std::string EasyBotMod::outgoingFilterReason(PlayerInfo const& info, std::string const& message) const {
    auto const& rule = mConfig.chat_filter.game_to_group;
    for (auto const& name : rule.blocked_player_names) {
        if (equalsIgnoreCase(name, info.name)) {
            return "此玩家已被禁止转发消息";
        }
    }
    for (auto const& uuid : rule.blocked_player_uuids) {
        if (equalsIgnoreCase(uuid, info.uuid)) {
            return "此玩家已被禁止转发消息";
        }
    }
    return filterRuleReason(rule, message);
}

bool EasyBotMod::incomingBlocked(std::string const& text) const {
    return !filterRuleReason(mConfig.chat_filter.group_to_game, text).empty();
}

void EasyBotMod::queryBindStatusToPlayer(std::string const& playerName) {
    std::thread([playerName] {
        auto& mod    = EasyBotMod::getInstance();
        auto  status = mod.bridge().queryBindStatus(playerName);
        if (!status) {
            mod.sendTo(playerName, "§f[§c!§f] §c查询绑定状态失败,请稍后再试");
            return;
        }

        bool bound = jsonBool(*status, "is_bound", false);
        auto accounts = status->find("social_accounts");
        std::vector<std::string> lines;
        if (bound && accounts != status->end() && accounts->is_array()) {
            for (auto const& account : *accounts) {
                if (!account.is_object()) {
                    continue;
                }
                lines.push_back(
                    "§f  §a" + jsonStr(account, "platform") + " §f- §e" + jsonStr(account, "name") + " §7("
                    + jsonStr(account, "uuid") + ")"
                );
            }
        }
        if (lines.empty()) {
            mod.sendTo(playerName, "§f[§a!§f] §f你尚未绑定任何社交平台");
            return;
        }
        mod.sendTo(playerName, "§f[§a!§f] §f已绑定的社交平台:");
        for (auto const& line : lines) {
            mod.sendTo(playerName, line);
        }
    }).detach();
}

void EasyBotMod::beginBind(std::string const& playerName, bool force) {
    Config config = mConfig;
    std::thread([playerName, force, config] {
        auto& mod = EasyBotMod::getInstance();
        if (!force) {
            auto status = mod.bridge().queryBindStatus(playerName);
            if (!status) {
                mod.sendTo(playerName, utils::replaceAll(config.message.bind_fail, "#why", "无法连接 EasyBot"));
                return;
            }
            if (jsonBool(*status, "is_bound", false)) {
                mod.sendTo(playerName, "§f[§a!§f] §f你已绑定以下社交平台:");
                auto accounts = status->find("social_accounts");
                if (accounts != status->end() && accounts->is_array()) {
                    for (auto const& account : *accounts) {
                        if (!account.is_object()) {
                            continue;
                        }
                        mod.sendTo(
                            playerName,
                            "§f  §c" + jsonStr(account, "platform") + " §f- §c" + jsonStr(account, "name")
                                + " §7(" + jsonStr(account, "uuid") + ")"
                        );
                    }
                }
                mod.sendTo(playerName, "§f[§a!§f] §f验证码只能用于绑定§c新平台§f,无法重复绑定已有平台");
                mod.sendTo(playerName, "§f如需继续生成验证码,请输入 §a/easybot bind confirm");
                return;
            }
        }

        auto result = mod.bridge().startBind(playerName);
        if (!result) {
            mod.sendTo(playerName, utils::replaceAll(config.message.bind_fail, "#why", "无法连接 EasyBot"));
            return;
        }

        std::string message = config.message.bind_start;
        message             = utils::replaceAll(message, "#code", jsonStr(*result, "code"));
        message             = utils::replaceAll(message, "#time", jsonStr(*result, "time"));
        mod.sendTo(playerName, message);
    }).detach();
}

void EasyBotMod::notifyAt(std::string const& playerName) {
    if (playerName.empty()) {
        return;
    }
    auto const& at = mConfig.event.on_at;
    if (!at.enable) {
        return;
    }

    std::string selector = "@a[name=\"" + utils::escapeSelector(playerName) + "\"]";

    if (at.play_sound) {
        std::string sound = "block.anvil.land";
        std::string volume = "0.5";
        std::string pitch  = "2";
        if (at.sound == 1) {
            sound  = "block.note_block.cow_bell";
            volume = "1";
            pitch  = "1";
        } else if (at.sound == 2) {
            sound  = "block.amethyst_block.resonate";
            volume = "10";
            pitch  = "1";
        }
        std::string command = "execute as " + selector + " at @s run playsound " + sound + " @s ~ ~ ~ " + volume
                            + " " + pitch;
        std::thread([command] {
            for (int i = 0; i < 3; ++i) {
                try {
                    ll::thread::ServerThreadExecutor::getDefault().execute(
                        [command] { EasyBotMod::getInstance().runConsoleCommand(command); }
                    );
                } catch (...) {
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }
        }).detach();
    }

    if (!at.title.empty()) {
        std::string raw = "{\"rawtext\":[{\"text\":\"" + utils::jsonEscape(utils::colorize(at.title)) + "\"}]}";
        runConsoleCommand("titleraw " + selector + " title " + raw);
    }
    if (!at.sub_title.empty()) {
        std::string raw =
            "{\"rawtext\":[{\"text\":\"" + utils::jsonEscape(utils::colorize(at.sub_title)) + "\"}]}";
        runConsoleCommand("titleraw " + selector + " subtitle " + raw);
    }
}

void EasyBotMod::registerCommands() {
    ll::event::EventBus::getInstance().emplaceListener<ll::event::ServerCommandRegisterEvent>(
        [](ll::event::ServerCommandRegisterEvent&) {
            EasyBotMod::getInstance().registerCommandHandles();
        }
    );
    if (ll::service::getCommandRegistry(false)) {
        registerCommandHandles();
    }
}

void EasyBotMod::registerCommandHandles() {
    using namespace ll::command;

    auto& command = CommandRegistrar::getInstance(false).getOrCreateCommand(
        "easybot",
        "EasyBot-LeviLamina 聊天互通",
        CommandPermissionLevel::Any
    );

            auto help = [](CommandOutput& output) {
                auto& mod = EasyBotMod::getInstance();
                output.success("§f[§a!§f] §aEasyBot-LeviLamina §f命令:");
                if (mod.commandEnabled("bind")) output.success("§a/easybot bind §f- 绑定社交账号");
                if (mod.commandEnabled("confirm")) output.success("§a/easybot bind confirm §f- 重新生成验证码");
                if (mod.commandEnabled("confirm")) output.success("§a/easybot confirm <code> §f- 确认跨平台绑定");
                if (mod.commandEnabled("status")) output.success("§a/easybot status §f- 查询绑定状态");
                output.success("§a/easybot info §f- 查看连接状态");
                if (mod.commandEnabled("reload")) output.success("§a/easybot reload §f- 重载配置");
                if (mod.commandEnabled("config")) output.success("§a/easybot config <配置项> [秒数] §f- 播报冷却");
                if (mod.commandEnabled("esay")) output.success("§a/esay <消息> §f- 同步消息到群");
            };

            command.overload().execute([help](CommandOrigin const&, CommandOutput& output) {
                if (!EasyBotMod::getInstance().commandEnabled("help")) {
                    output.error("§c此命令已禁用");
                    return;
                }
                help(output);
            });
            command.overload().text("help").execute([help](CommandOrigin const&, CommandOutput& output) {
                if (!EasyBotMod::getInstance().commandEnabled("help")) {
                    output.error("§c此命令已禁用");
                    return;
                }
                help(output);
            });

            command.overload().text("bind").execute([](CommandOrigin const& origin, CommandOutput& output) {
                auto& mod    = EasyBotMod::getInstance();
                auto  config = mod.config();
                auto* player = originPlayer(origin);
                if (player == nullptr) {
                    output.error("该命令只能由玩家执行");
                    return;
                }
                if (!mod.commandEnabled("bind")) {
                    output.error("§c此命令已禁用");
                    return;
                }
                if (!config.command.allow_bind) {
                    output.error("服务器已关闭绑定功能");
                    return;
                }
                if (!mod.bridge().ready()) {
                    output.error(utils::colorize(config.message.not_ready));
                    return;
                }
                output.success("§f[§a!§f] §a正在请求绑定,请稍候...");
                mod.beginBind(player->getRealName(), false);
            });

            command.overload().text("bind").text("confirm").execute(
                [](CommandOrigin const& origin, CommandOutput& output) {
                    auto& mod    = EasyBotMod::getInstance();
                    auto  config = mod.config();
                    auto* player = originPlayer(origin);
                    if (player == nullptr) {
                        output.error("该命令只能由玩家执行");
                        return;
                    }
                    if (!mod.commandEnabled("confirm")) {
                        output.error("§c此命令已禁用");
                        return;
                    }
                    if (!config.command.allow_bind) {
                        output.error("服务器已关闭绑定功能");
                        return;
                    }
                    if (!mod.bridge().ready()) {
                        output.error(utils::colorize(config.message.not_ready));
                        return;
                    }
                    output.success("§f[§a!§f] §a正在生成新的绑定验证码...");
                    mod.beginBind(player->getRealName(), true);
                }
            );

            command.overload<ConfirmCommandParam>().text("confirm").required("code").execute(
                [](CommandOrigin const& origin, CommandOutput& output, ConfirmCommandParam const& param) {
                    auto& mod    = EasyBotMod::getInstance();
                    auto  config = mod.config();
                    if (!mod.commandEnabled("confirm")) {
                        output.error("§c此命令已禁用");
                        return;
                    }
                    if (!config.command.allow_bind) {
                        output.error("服务器已关闭绑定功能");
                        return;
                    }
                    auto* player = originPlayer(origin);
                    if (player == nullptr) {
                        output.error("该命令只能由玩家执行");
                        return;
                    }
                    std::string name = player->getRealName();
                    std::string code = param.code;
                    output.success("§f[§a!§f] §a正在确认绑定...");

                    std::thread([name, code] {
                        auto& mod    = EasyBotMod::getInstance();
                        auto  result = mod.bridge().confirmBind(name, code);
                        if (!result) {
                            mod.sendTo(name, "§c确认绑定失败: 无法连接 EasyBot");
                            return;
                        }
                        bool        success = jsonBool(*result, "success", false);
                        std::string message = jsonStr(*result, "message", success ? "确认绑定完成" : "确认绑定失败");
                        mod.sendTo(name, std::string("§f[") + (success ? "§a!§f" : "§c!§f") + "] " + message);
                    }).detach();
                }
            );

            command.overload().text("reload").execute([](CommandOrigin const& origin, CommandOutput& output) {
                auto& mod = EasyBotMod::getInstance();
                if (!mod.commandEnabled("reload")) {
                    output.error("§c此命令已禁用");
                    return;
                }
                if (origin.getPermissionsLevel() < CommandPermissionLevel::Admin) {
                    output.error("§c你没有权限执行此命令");
                    return;
                }
                mod.reloadConfig();
                if (mod.config().service.token.empty()) {
                    output.error("§c重载失败: service.token 为空");
                } else {
                    output.success("§f[§a!§f] §a配置文件已重载");
                }
            });

            command.overload().text("info").execute([](CommandOrigin const&, CommandOutput& output) {
                auto& mod = EasyBotMod::getInstance();
                output.success(
                    "§fEasyBot-LeviLamina §av{} §f作者: {}",
                    std::string(EASYBOT_VERSION),
                    std::string(EASYBOT_AUTHOR)
                );
                output.success(
                    "§f连接: {} 状态: {}",
                    mod.config().service.url,
                    mod.bridge().ready() ? "§a已连接" : "§c未连接"
                );
                output.success("§f服务器名: {}", mod.bridge().serverName());
            });

            command.overload().text("status").execute([](CommandOrigin const& origin, CommandOutput& output) {
                auto& mod = EasyBotMod::getInstance();
                if (!mod.commandEnabled("status")) {
                    output.error("§c此命令已禁用");
                    return;
                }
                auto* player = originPlayer(origin);
                if (player == nullptr) {
                    output.error("该命令只能由玩家执行");
                    return;
                }
                if (!mod.bridge().ready()) {
                    output.error(utils::colorize(mod.config().message.not_ready));
                    return;
                }
                output.success("§f[§a!§f] §a正在查询绑定状态...");
                mod.queryBindStatusToPlayer(player->getRealName());
            });

            command.overload().text("config").execute([](CommandOrigin const& origin, CommandOutput& output) {
                auto& mod = EasyBotMod::getInstance();
                if (!mod.commandEnabled("config")) {
                    output.error("§c此命令已禁用");
                    return;
                }
                if (origin.getPermissionsLevel() < CommandPermissionLevel::Admin) {
                    output.error("§c你没有权限执行此命令");
                    return;
                }
                output.success(
                    "§async.join_cooldown_seconds §f= §a{} §f秒",
                    mod.cooldownValue("sync.join_cooldown_seconds")
                );
                output.success(
                    "§async.quit_cooldown_seconds §f= §a{} §f秒",
                    mod.cooldownValue("sync.quit_cooldown_seconds")
                );
                output.success(
                    "§async.death_cooldown_seconds §f= §a{} §f秒",
                    mod.cooldownValue("sync.death_cooldown_seconds")
                );
                output.success("§7用法: /easybot config <配置项> [秒数], 0 或负数关闭冷却");
            });

            command.overload<ConfigViewCommandParam>().text("config").required("key").execute(
                [](CommandOrigin const& origin, CommandOutput& output, ConfigViewCommandParam const& param) {
                    auto& mod = EasyBotMod::getInstance();
                    if (!mod.commandEnabled("config")) {
                        output.error("§c此命令已禁用");
                        return;
                    }
                    if (origin.getPermissionsLevel() < CommandPermissionLevel::Admin) {
                        output.error("§c你没有权限执行此命令");
                        return;
                    }
                    if (param.key != "sync.join_cooldown_seconds" && param.key != "sync.quit_cooldown_seconds"
                        && param.key != "sync.death_cooldown_seconds") {
                        output.error(
                            "§c仅支持 sync.join_cooldown_seconds / sync.quit_cooldown_seconds / "
                            "sync.death_cooldown_seconds"
                        );
                        return;
                    }
                    output.success("§a{} §f= §a{} §f秒", param.key, mod.cooldownValue(param.key));
                }
            );

            command.overload<ConfigSetCommandParam>().text("config").required("key").required("seconds").execute(
                [](CommandOrigin const& origin, CommandOutput& output, ConfigSetCommandParam const& param) {
                    auto& mod = EasyBotMod::getInstance();
                    if (!mod.commandEnabled("config")) {
                        output.error("§c此命令已禁用");
                        return;
                    }
                    if (origin.getPermissionsLevel() < CommandPermissionLevel::Admin) {
                        output.error("§c你没有权限执行此命令");
                        return;
                    }
                    if (!mod.setCooldownValue(param.key, param.seconds)) {
                        output.error(
                            "§c仅支持 sync.join_cooldown_seconds / sync.quit_cooldown_seconds / "
                            "sync.death_cooldown_seconds"
                        );
                        return;
                    }
                    output.success("§a已保存并生效: {} = {} 秒", param.key, param.seconds);
                }
            );

            auto& esay = CommandRegistrar::getInstance(false).getOrCreateCommand(
                "esay",
                "发送消息到 QQ 群",
                CommandPermissionLevel::Any
            );
            esay.overload<EsayCommandParam>().required("message").execute(
                [](CommandOrigin const& origin, CommandOutput& output, EsayCommandParam const& param) {
                    auto& mod = EasyBotMod::getInstance();
                    if (!mod.commandEnabled("esay")) {
                        output.error("§c此命令已禁用");
                        return;
                    }
                    if (!mod.bridge().ready()) {
                        output.error(utils::colorize(mod.config().message.not_ready));
                        return;
                    }

                    PlayerInfo info;
                    if (auto* player = originPlayer(origin)) {
                        info = mod.makeInfo(*player);
                    } else {
                        info.name = "CONSOLE";
                        info.uuid = "";
                        info.ip   = "127.0.0.1";
                    }

                    std::string reason = mod.outgoingFilterReason(info, param.message.mText);
                    if (!reason.empty()) {
                        output.error("§c" + reason);
                        return;
                    }

                    if (mod.bridge().syncMoney() > 0) {
                        output.success("§e基岩版无经济系统,已忽略消息同步扣费");
                    }
                    mod.bridge().syncMessage(info, param.message.mText, true);
                    output.success(utils::colorize(mod.config().message.sync_success));
                }
            );
}

} // namespace easybot

LL_REGISTER_MOD(easybot::EasyBotMod, easybot::EasyBotMod::getInstance());

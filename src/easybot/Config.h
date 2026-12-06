#pragma once

#include <string>
#include <vector>

namespace easybot {

struct ServiceConfig {
    std::string url           = "ws://127.0.0.1:26990/bridge";
    std::string token{};
    bool        ignore_error  = false;
    bool        update_notify = true;
};

struct CommandEnabledConfig {
    bool help    = true;
    bool bind    = true;
    bool confirm = true;
    bool status  = true;
    bool reload  = true;
    bool config  = true;
    bool esay    = true;
};

struct CommandConfig {
    bool                 allow_bind = true;
    CommandEnabledConfig enabled;
};

struct MessageConfig {
    std::string bind_start =
        "§f[§a!§f] 开始绑定,请在群 §e123456 §f输入 '绑定 #code' 进行绑定!\n"
        "§f[§c!§f] 请在§a #time §f前完成验证,到时将自动取消绑定!";
    std::string bind_success   = "§f[§a!§f] 绑定§f §a#account §f(§a#name§f) 成功!";
    std::string bind_fail      = "§f[§c!§f] §c绑定失败 #why";
    std::string sync_success   = "§f[§a!§f] §f发送成功!";
    std::string cross_bind     = "§f[§a!§f] §a#origin §f玩家请求绑定 §a#platform§f,请在群发送 确认绑定 #code";
    std::string not_ready      = "§f[§c!§f] §cEasyBot 尚未连接,请稍后再试";
    std::string offline_kick   = "§c服务器与 EasyBot 通信异常,请稍后重试";
};

struct OnAtConfig {
    bool        enable     = true;
    std::string title      = "§a有人@你";
    std::string sub_title  = "§a请及时处理";
    bool        find       = true;
    bool        play_sound = true;
    int         sound      = 0;
};

struct EventConfig {
    bool                     enable_success_event = false;
    std::vector<std::string> bind_success         = {"say $player 绑定成功! QQ: $account 昵称: $name"};
    OnAtConfig               on_at;
};

struct SkipOptions {
    bool skip_join  = false;
    bool skip_quit  = false;
    bool skip_chat  = false;
    bool skip_death = false;
};

struct SyncConfig {
    bool chat_image_support    = true;
    int  join_cooldown_seconds = 0;
    int  quit_cooldown_seconds = 0;
    int  death_cooldown_seconds = 0;
};

struct ChatFilterOutgoingRule {
    int                      max_length = 0;
    std::vector<std::string> blocked_keywords;
    std::vector<std::string> blocked_player_names;
    std::vector<std::string> blocked_player_uuids;
};

struct ChatFilterIncomingRule {
    int                      max_length = 0;
    std::vector<std::string> blocked_keywords;
};

struct ChatFilterConfig {
    ChatFilterOutgoingRule game_to_group;
    ChatFilterIncomingRule group_to_game;
};

struct Config {
    int              version = 2;
    ServiceConfig    service;
    CommandConfig    command;
    ChatFilterConfig chat_filter;
    MessageConfig    message;
    EventConfig      event;
    bool             debug = false;
    SkipOptions      skip_options;
    SyncConfig       sync;
};

} // namespace easybot

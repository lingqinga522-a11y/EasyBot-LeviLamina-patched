#pragma once

#include <string>

namespace easybot {

// 兼容 Java 版 PlaceholderAPI 的 %xxx% 变量解析（只支持内置变量）。
//
// 带玩家标识时写成 %变量:<id>%，id 支持玩家名、XUID、UUID，例如：
//   %player_name:Steve%
//   %player_x:2535412345678901%
// playerName 为默认上下文，token 不带 :id 时使用。
std::string resolvePlaceholders(std::string const& text, std::string const& playerName);

} // namespace easybot

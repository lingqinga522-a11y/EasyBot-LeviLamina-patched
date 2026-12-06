#pragma once

#include <chrono>
#include <cstddef>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

namespace easybot::utils {

std::string replaceAll(std::string text, std::string_view from, std::string_view to);
std::string colorize(std::string text);
std::string randomBytes(std::size_t size);
std::string randomHex(std::size_t bytes);
std::string base64Encode(std::string_view data);
std::string sha1Raw(std::string_view data);
std::string escapeSelector(std::string_view value);
std::string jsonEscape(std::string_view value);
std::string stripColorCodes(std::string text);
std::string stripPort(std::string text);
std::string toLowerAscii(std::string text);
std::size_t utf8Length(std::string_view text);

} // namespace easybot::utils

namespace easybot {

class Cooldown {
public:
    bool allow(std::string const& key, int seconds);
    void clear();

private:
    std::mutex                                                                  mMutex;
    int                                                                         mSeconds = -1;
    std::unordered_map<std::string, std::chrono::steady_clock::time_point>      mLast;
};

} // namespace easybot

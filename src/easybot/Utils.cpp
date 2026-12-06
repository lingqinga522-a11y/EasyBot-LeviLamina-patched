#include "easybot/Utils.h"

#include <cstdint>
#include <cstdio>
#include <random>
#include <utility>

namespace easybot::utils {

namespace {

inline std::uint32_t rotl(std::uint32_t value, int shift) {
    return (value << shift) | (value >> (32 - shift));
}

} // namespace

std::string replaceAll(std::string text, std::string_view from, std::string_view to) {
    if (from.empty()) {
        return text;
    }
    std::size_t pos = 0;
    while ((pos = text.find(from, pos)) != std::string::npos) {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
    return text;
}

std::string colorize(std::string text) {
    // Bedrock text uses UTF-8, so the section sign is two bytes.
    return replaceAll(std::move(text), "&", "\xC2\xA7");
}

std::string randomBytes(std::size_t size) {
    static thread_local std::mt19937_64 rng(std::random_device{}());
    std::uniform_int_distribution<int> dist(0, 255);
    std::string out(size, '\0');
    for (char& c : out) {
        c = static_cast<char>(dist(rng));
    }
    return out;
}

std::string randomHex(std::size_t bytes) {
    std::string raw = randomBytes(bytes);
    std::string out;
    out.reserve(raw.size() * 2);
    char buf[3];
    for (unsigned char c : raw) {
        std::snprintf(buf, sizeof(buf), "%02x", static_cast<unsigned>(c));
        out += buf;
    }
    return out;
}

std::string base64Encode(std::string_view data) {
    static constexpr char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((data.size() + 2) / 3) * 4);
    std::size_t i = 0;
    while (i + 3 <= data.size()) {
        std::uint32_t chunk = (std::uint32_t(std::uint8_t(data[i])) << 16)
                            | (std::uint32_t(std::uint8_t(data[i + 1])) << 8)
                            | std::uint32_t(std::uint8_t(data[i + 2]));
        out += table[(chunk >> 18) & 0x3F];
        out += table[(chunk >> 12) & 0x3F];
        out += table[(chunk >> 6) & 0x3F];
        out += table[chunk & 0x3F];
        i += 3;
    }
    std::size_t remain = data.size() - i;
    if (remain == 1) {
        std::uint32_t chunk = std::uint32_t(std::uint8_t(data[i])) << 16;
        out += table[(chunk >> 18) & 0x3F];
        out += table[(chunk >> 12) & 0x3F];
        out += "==";
    } else if (remain == 2) {
        std::uint32_t chunk = (std::uint32_t(std::uint8_t(data[i])) << 16)
                            | (std::uint32_t(std::uint8_t(data[i + 1])) << 8);
        out += table[(chunk >> 18) & 0x3F];
        out += table[(chunk >> 12) & 0x3F];
        out += table[(chunk >> 6) & 0x3F];
        out += '=';
    }
    return out;
}

std::string sha1Raw(std::string_view data) {
    std::uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};

    std::string message(data);
    std::uint64_t bitLength = static_cast<std::uint64_t>(message.size()) * 8;
    message.push_back(static_cast<char>(0x80));
    while (message.size() % 64 != 56) {
        message.push_back('\0');
    }
    for (int i = 7; i >= 0; --i) {
        message.push_back(static_cast<char>((bitLength >> (i * 8)) & 0xFF));
    }

    for (std::size_t offset = 0; offset < message.size(); offset += 64) {
        std::uint32_t w[80]{};
        for (int i = 0; i < 16; ++i) {
            w[i] = (std::uint32_t(std::uint8_t(message[offset + i * 4])) << 24)
                 | (std::uint32_t(std::uint8_t(message[offset + i * 4 + 1])) << 16)
                 | (std::uint32_t(std::uint8_t(message[offset + i * 4 + 2])) << 8)
                 | std::uint32_t(std::uint8_t(message[offset + i * 4 + 3]));
        }
        for (int i = 16; i < 80; ++i) {
            w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        }

        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            std::uint32_t f = 0;
            std::uint32_t k = 0;
            if (i < 20) {
                f = (b & c) | ((~b) & d);
                k = 0x5A827999;
            } else if (i < 40) {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDC;
            } else {
                f = b ^ c ^ d;
                k = 0xCA62C1D6;
            }
            std::uint32_t temp = rotl(a, 5) + f + e + k + w[i];
            e                  = d;
            d                  = c;
            c                  = rotl(b, 30);
            b                  = a;
            a                  = temp;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
    }

    std::string out(20, '\0');
    for (int i = 0; i < 5; ++i) {
        out[i * 4]     = static_cast<char>((h[i] >> 24) & 0xFF);
        out[i * 4 + 1] = static_cast<char>((h[i] >> 16) & 0xFF);
        out[i * 4 + 2] = static_cast<char>((h[i] >> 8) & 0xFF);
        out[i * 4 + 3] = static_cast<char>(h[i] & 0xFF);
    }
    return out;
}

std::string escapeSelector(std::string_view value) {
    std::string out;
    out.reserve(value.size());
    for (char c : value) {
        if (c == '\\' || c == '"') {
            out += '\\';
        }
        out += c;
    }
    return out;
}

std::string jsonEscape(std::string_view value) {
    std::string out;
    out.reserve(value.size() + 8);
    char buf[8];
    for (unsigned char c : value) {
        switch (c) {
        case '\\':
            out += "\\\\";
            break;
        case '"':
            out += "\\\"";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c < 0x20) {
                std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out += static_cast<char>(c);
            }
        }
    }
    return out;
}

namespace {

bool isMinecraftCode(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'k' && c <= 'o') || c == 'r' || c == 'x'
        || (c >= 'A' && c <= 'F') || (c >= 'K' && c <= 'O') || c == 'R' || c == 'X';
}

} // namespace

std::string stripColorCodes(std::string text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        if (i + 2 < text.size() && static_cast<unsigned char>(text[i]) == 0xC2
            && static_cast<unsigned char>(text[i + 1]) == 0xA7 && isMinecraftCode(text[i + 2])) {
            i += 3;
            continue;
        }
        out += text[i++];
    }
    return out;
}

std::string stripPort(std::string text) {
    if (!text.empty() && text.front() == '[') {
        auto close = text.find(']');
        if (close != std::string::npos) {
            return text.substr(1, close - 1);
        }
        return text;
    }
    auto colon = text.rfind(':');
    if (colon != std::string::npos && text.find(':') == colon) {
        text.erase(colon);
    }
    return text;
}

std::string toLowerAscii(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return text;
}

std::size_t utf8Length(std::string_view text) {
    std::size_t length = 0;
    for (unsigned char c : text) {
        if ((c & 0xC0) != 0x80) {
            ++length;
        }
    }
    return length;
}

} // namespace easybot::utils

namespace easybot {

bool Cooldown::allow(std::string const& key, int seconds) {
    std::lock_guard lock(mMutex);
    if (seconds <= 0) {
        if (seconds != mSeconds) {
            mSeconds = seconds;
            mLast.clear();
        }
        return true;
    }
    if (seconds != mSeconds) {
        mSeconds = seconds;
        mLast.clear();
    }
    auto now = std::chrono::steady_clock::now();
    if (mLast.size() > 1024) {
        auto cutoff = now - std::chrono::seconds(seconds);
        for (auto it = mLast.begin(); it != mLast.end();) {
            if (it->second < cutoff) {
                it = mLast.erase(it);
            } else {
                ++it;
            }
        }
    }
    auto it  = mLast.find(key);
    if (it != mLast.end() && now - it->second < std::chrono::seconds(seconds)) {
        return false;
    }
    mLast[key] = now;
    return true;
}

void Cooldown::clear() {
    std::lock_guard lock(mMutex);
    mLast.clear();
    mSeconds = -1;
}

} // namespace easybot

#include "easybot/WsClient.h"

#include "easybot/Utils.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace easybot {

namespace {

constexpr char kWebSocketGuid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
constexpr std::size_t kMaxMessageBytes = 8 * 1024 * 1024;

std::int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()
    )
        .count();
}

bool ensureWinsock() {
    static bool ok = [] {
        WSADATA data{};
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return ok;
}

} // namespace

WsClient::WsClient() = default;

WsClient::~WsClient() { close(); }

void WsClient::setMessageHandler(std::function<void(std::string)> handler) {
    mHandler = std::move(handler);
}

void WsClient::resolveUrl(std::string const& url, std::string& error) {
    error.clear();
    std::string rest;
    if (url.rfind("ws://", 0) == 0) {
        rest = url.substr(5);
    } else if (url.rfind("wss://", 0) == 0) {
        error = "wss:// 暂不支持,请使用 ws://";
        return;
    } else {
        error = "服务地址必须以 ws:// 开头";
        return;
    }

    auto slash = rest.find('/');
    std::string hostPort = slash == std::string::npos ? rest : rest.substr(0, slash);
    mPath                = slash == std::string::npos ? "/" : rest.substr(slash);

    auto colon = hostPort.rfind(':');
    if (!hostPort.empty() && hostPort.front() == '[') {
        auto close = hostPort.find(']');
        if (close != std::string::npos) {
            mHost = hostPort.substr(1, close - 1);
            if (close + 1 < hostPort.size() && hostPort[close + 1] == ':') {
                mPort = std::atoi(hostPort.c_str() + close + 2);
            } else {
                mPort = 80;
            }
        }
    } else if (colon == std::string::npos) {
        mHost = hostPort;
        mPort = 80;
    } else {
        mHost = hostPort.substr(0, colon);
        mPort = std::atoi(hostPort.c_str() + colon + 1);
    }
    if (mHost.empty()) {
        error = "服务地址缺少主机名";
    }
    if (mPort <= 0 || mPort > 65535) {
        mPort = 80;
    }
}

bool WsClient::connect(std::string const& url, std::string& error) {
    if (mOpen) {
        return true;
    }
    if (!ensureWinsock()) {
        error = "WSAStartup 失败";
        return false;
    }

    resolveUrl(url, error);
    if (!error.empty()) {
        return false;
    }

    addrinfo hints{};
    hints.ai_family   = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    addrinfo*   result  = nullptr;
    std::string portStr = std::to_string(mPort);
    if (getaddrinfo(mHost.c_str(), portStr.c_str(), &hints, &result) != 0) {
        error = "无法解析主机 " + mHost;
        return false;
    }

    SOCKET socketHandle = INVALID_SOCKET;
    for (addrinfo* entry = result; entry != nullptr; entry = entry->ai_next) {
        socketHandle = ::socket(entry->ai_family, entry->ai_socktype, entry->ai_protocol);
        if (socketHandle == INVALID_SOCKET) {
            continue;
        }

        u_long nonBlocking = 1;
        ioctlsocket(socketHandle, FIONBIO, &nonBlocking);
        int rc = ::connect(socketHandle, entry->ai_addr, static_cast<int>(entry->ai_addrlen));
        if (rc != 0) {
            int err = WSAGetLastError();
            if (err != WSAEWOULDBLOCK) {
                ::closesocket(socketHandle);
                socketHandle = INVALID_SOCKET;
                continue;
            }
            fd_set writeSet;
            fd_set errorSet;
            FD_ZERO(&writeSet);
            FD_ZERO(&errorSet);
            FD_SET(socketHandle, &writeSet);
            FD_SET(socketHandle, &errorSet);
            timeval timeout{3, 0};
            int     selected = ::select(0, nullptr, &writeSet, &errorSet, &timeout);
            if (selected <= 0 || FD_ISSET(socketHandle, &errorSet)) {
                ::closesocket(socketHandle);
                socketHandle = INVALID_SOCKET;
                continue;
            }
            int soError = 0;
            int soLen   = static_cast<int>(sizeof(soError));
            if (getsockopt(socketHandle, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soError), &soLen) != 0
                || soError != 0) {
                ::closesocket(socketHandle);
                socketHandle = INVALID_SOCKET;
                continue;
            }
        }
        nonBlocking = 0;
        ioctlsocket(socketHandle, FIONBIO, &nonBlocking);
        break;
    }
    freeaddrinfo(result);

    if (socketHandle == INVALID_SOCKET) {
        error = "无法连接 " + mHost + ":" + portStr;
        return false;
    }

    DWORD timeout = 5000;
    setsockopt(socketHandle, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<char const*>(&timeout), sizeof(timeout));
    timeout = 10000;
    setsockopt(socketHandle, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<char const*>(&timeout), sizeof(timeout));

    mSocket = static_cast<std::uintptr_t>(socketHandle);
    mStop   = false;

    std::string key = utils::base64Encode(utils::randomBytes(16));
    if (!handshake(key)) {
        error = "WebSocket 握手失败";
        ::closesocket(socketHandle);
        mSocket = invalidSocket();
        return false;
    }

    timeout = 500;
    setsockopt(socketHandle, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<char const*>(&timeout), sizeof(timeout));

    mOpen = true;
    mLastActive = nowMs();
    try {
        mThread = std::thread(&WsClient::readLoop, this);
    } catch (...) {
        mOpen = false;
        ::shutdown(socketHandle, SD_BOTH);
        ::closesocket(socketHandle);
        mSocket = invalidSocket();
        error   = "创建读取线程失败";
        return false;
    }
    return true;
}

bool WsClient::handshake(std::string const& key) {
    std::string hostHeader = mHost.find(':') != std::string::npos ? "[" + mHost + "]" : mHost;
    std::string request;
    request += "GET " + mPath + " HTTP/1.1\r\n";
    request += "Host: " + hostHeader + ":" + std::to_string(mPort) + "\r\n";
    request += "Upgrade: websocket\r\n";
    request += "Connection: Upgrade\r\n";
    request += "Sec-WebSocket-Key: " + key + "\r\n";
    request += "Sec-WebSocket-Version: 13\r\n";
    request += "\r\n";
    if (!sendAll(request)) {
        return false;
    }

    std::string response;
    char        buffer[1024];
    while (response.find("\r\n\r\n") == std::string::npos && response.size() < 16384) {
        int received = ::recv(static_cast<SOCKET>(mSocket), buffer, static_cast<int>(sizeof(buffer)), 0);
        if (received <= 0) {
            return false;
        }
        response.append(buffer, received);
    }
    auto headerEnd = response.find("\r\n\r\n");
    if (headerEnd == std::string::npos || response.find(" 101 ") == std::string::npos) {
        return false;
    }

    std::string expected = utils::base64Encode(utils::sha1Raw(key + kWebSocketGuid));
    std::string headers  = utils::toLowerAscii(response.substr(0, headerEnd));
    auto        acceptAt = headers.find("sec-websocket-accept:");
    if (acceptAt == std::string::npos) {
        return false;
    }
    auto        valueBegin = acceptAt + std::string("sec-websocket-accept:").size();
    auto        valueEnd   = headers.find("\r\n", valueBegin);
    std::string accept     = headers.substr(valueBegin, valueEnd == std::string::npos ? std::string::npos : valueEnd - valueBegin);
    while (!accept.empty() && (accept.front() == ' ' || accept.front() == '\t')) {
        accept.erase(accept.begin());
    }
    while (!accept.empty() && (accept.back() == ' ' || accept.back() == '\t')) {
        accept.pop_back();
    }
    if (utils::toLowerAscii(accept) != utils::toLowerAscii(expected)) {
        return false;
    }

    mPending = response.substr(headerEnd + 4);
    return true;
}

bool WsClient::sendAll(std::string const& data) {
    if (mSocket == invalidSocket()) {
        return false;
    }
    std::size_t sent = 0;
    while (sent < data.size()) {
        int written = ::send(
            static_cast<SOCKET>(mSocket),
            data.data() + sent,
            static_cast<int>(data.size() - sent),
            0
        );
        if (written <= 0) {
            return false;
        }
        sent += static_cast<std::size_t>(written);
    }
    return true;
}

bool WsClient::sendFrame(unsigned char opcode, std::string const& payload) {
    std::lock_guard lock(mSendMutex);
    if (!mOpen || mSocket == invalidSocket()) {
        return false;
    }

    std::string frame;
    frame.push_back(static_cast<char>(0x80 | opcode));

    std::size_t length = payload.size();
    if (length < 126) {
        frame.push_back(static_cast<char>(0x80 | length));
    } else if (length <= 0xFFFF) {
        frame.push_back(static_cast<char>(0x80 | 126));
        frame.push_back(static_cast<char>((length >> 8) & 0xFF));
        frame.push_back(static_cast<char>(length & 0xFF));
    } else {
        frame.push_back(static_cast<char>(0x80 | 127));
        for (int i = 7; i >= 0; --i) {
            frame.push_back(static_cast<char>((static_cast<std::uint64_t>(length) >> (i * 8)) & 0xFF));
        }
    }

    std::string mask = utils::randomBytes(4);
    frame += mask;
    for (std::size_t i = 0; i < length; ++i) {
        frame.push_back(static_cast<char>(payload[i] ^ mask[i % 4]));
    }
    return sendAll(frame);
}

bool WsClient::send(std::string const& text) { return sendFrame(0x1, text); }

void WsClient::ping() { sendFrame(0x9, std::string()); }

bool WsClient::processBuffer(std::string& buffer, std::string& fragment) {
    while (true) {
        if (buffer.size() < 2) {
            return true;
        }
        unsigned char b0       = static_cast<unsigned char>(buffer[0]);
        unsigned char b1       = static_cast<unsigned char>(buffer[1]);
        bool          final    = (b0 & 0x80) != 0;
        unsigned char opcode   = b0 & 0x0F;
        bool          masked   = (b1 & 0x80) != 0;
        std::uint64_t length   = b1 & 0x7F;
        std::size_t   position = 2;
        if (length == 126) {
            if (buffer.size() < 4) {
                return true;
            }
            length = (static_cast<std::uint64_t>(static_cast<unsigned char>(buffer[2])) << 8)
                   | static_cast<unsigned char>(buffer[3]);
            position = 4;
        } else if (length == 127) {
            if (buffer.size() < 10) {
                return true;
            }
            length = 0;
            for (int i = 0; i < 8; ++i) {
                length = (length << 8) | static_cast<unsigned char>(buffer[position + i]);
            }
            position = 10;
        }

        std::size_t maskPosition = position;
        if (masked) {
            position += 4;
        }
        if (length > kMaxMessageBytes || fragment.size() + static_cast<std::size_t>(length) > kMaxMessageBytes) {
            return false;
        }
        if (buffer.size() < position + static_cast<std::size_t>(length)) {
            return true;
        }

        std::string payload = buffer.substr(position, static_cast<std::size_t>(length));
        if (masked) {
            for (std::size_t i = 0; i < payload.size(); ++i) {
                payload[i] = static_cast<char>(payload[i] ^ buffer[maskPosition + (i % 4)]);
            }
        }
        buffer.erase(0, position + static_cast<std::size_t>(length));

        if (opcode == 0x8) {
            sendFrame(0x8, payload);
            return false;
        }
        if (opcode == 0x9) {
            sendFrame(0xA, payload);
            continue;
        }
        if (opcode == 0xA) {
            continue;
        }
        if (opcode == 0x1 || opcode == 0x0) {
            fragment += payload;
            if (final) {
                try {
                    if (mHandler) {
                        mHandler(fragment);
                    }
                } catch (...) {
                }
                fragment.clear();
            }
        }
    }
}

void WsClient::readLoop() {
    std::string buffer = std::move(mPending);
    mPending.clear();
    std::string fragment;
    char        temp[8192];

    while (!mStop) {
        if (!buffer.empty() && !processBuffer(buffer, fragment)) {
            break;
        }

        int received = ::recv(static_cast<SOCKET>(mSocket), temp, static_cast<int>(sizeof(temp)), 0);
        if (received > 0) {
            mLastActive = nowMs();
            buffer.append(temp, received);
        } else if (received == 0) {
            break;
        } else {
            int err = WSAGetLastError();
            if (err == WSAETIMEDOUT || err == WSAEWOULDBLOCK || err == WSAEINTR) {
                continue;
            }
            break;
        }

        if (!processBuffer(buffer, fragment)) {
            break;
        }
    }

    mOpen = false;
}

void WsClient::close() {
    std::lock_guard lock(mCloseMutex);
    mStop = true;
    if (mSocket != invalidSocket()) {
        ::shutdown(static_cast<SOCKET>(mSocket), SD_BOTH);
    }
    if (mThread.joinable()) {
        if (mThread.get_id() == std::this_thread::get_id()) {
            mThread.detach();
        } else {
            mThread.join();
        }
    }
    {
        std::lock_guard sendLock(mSendMutex);
        if (mSocket != invalidSocket()) {
            ::closesocket(static_cast<SOCKET>(mSocket));
            mSocket = invalidSocket();
        }
    }
    mOpen = false;
    mStop = false;
}

} // namespace easybot

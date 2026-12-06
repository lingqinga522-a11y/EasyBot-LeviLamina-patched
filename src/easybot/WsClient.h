#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace easybot {

class WsClient {
public:
    WsClient();
    ~WsClient();

    WsClient(WsClient const&)            = delete;
    WsClient& operator=(WsClient const&) = delete;

    void setMessageHandler(std::function<void(std::string)> handler);

    bool connect(std::string const& url, std::string& error);
    void close();
    void ping();

    [[nodiscard]] bool         isOpen() const { return mOpen; }
    [[nodiscard]] std::int64_t lastActiveMs() const { return mLastActive.load(); }
    bool                       send(std::string const& text);

private:
    static constexpr std::uintptr_t invalidSocket() { return ~std::uintptr_t(0); }

    void resolveUrl(std::string const& url, std::string& error);
    bool handshake(std::string const& key);
    bool sendAll(std::string const& data);
    bool sendFrame(unsigned char opcode, std::string const& payload);
    bool processBuffer(std::string& buffer, std::string& fragment);
    void readLoop();

    std::uintptr_t                   mSocket{invalidSocket()};
    std::thread                      mThread;
    std::atomic<bool>                mOpen{false};
    std::atomic<bool>                mStop{false};
    std::atomic<std::int64_t>        mLastActive{0};
    std::mutex                       mSendMutex;
    std::mutex                       mCloseMutex;
    std::function<void(std::string)> mHandler;
    std::string                      mHost;
    std::string                      mPath;
    std::string                      mPending;
    int                              mPort{80};
};

} // namespace easybot

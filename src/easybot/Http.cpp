#include "easybot/Http.h"

#include <string>

#include <windows.h>
#include <winhttp.h>

namespace easybot::http {

namespace {

std::wstring widen(std::string const& text) {
    if (text.empty()) {
        return {};
    }
    int length = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), wide.data(), length);
    return wide;
}

bool request(
    std::string const& host,
    std::string const& path,
    std::wstring const& method,
    std::string const&  body,
    std::string&        response
) {
    HINTERNET session = WinHttpOpen(
        L"EasyBot-LeviLamina",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    );
    if (!session) {
        session = WinHttpOpen(
            L"EasyBot-LeviLamina",
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0
        );
    }
    if (!session) {
        return false;
    }

    bool      ok      = false;
    HINTERNET connect = WinHttpConnect(session, widen(host).c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (connect) {
        HINTERNET handle = WinHttpOpenRequest(
            connect,
            method.c_str(),
            widen(path).c_str(),
            nullptr,
            WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES,
            WINHTTP_FLAG_SECURE
        );
        if (handle) {
            WinHttpAddRequestHeaders(
                handle,
                L"User-Agent: EasyBot-LeviLamina\r\nAccept: application/json\r\nContent-Type: application/json\r\n",
                static_cast<DWORD>(-1),
                WINHTTP_ADDREQ_FLAG_ADD
            );
            void const* data     = body.empty() ? WINHTTP_NO_REQUEST_DATA : body.data();
            DWORD       dataSize = static_cast<DWORD>(body.size());
            if (WinHttpSendRequest(handle, WINHTTP_NO_ADDITIONAL_HEADERS, 0, const_cast<void*>(data), dataSize, dataSize, 0)
                && WinHttpReceiveResponse(handle, nullptr)) {
                DWORD status = 0;
                DWORD size   = sizeof(status);
                WinHttpQueryHeaders(
                    handle,
                    WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                    WINHTTP_HEADER_NAME_BY_INDEX,
                    &status,
                    &size,
                    WINHTTP_NO_HEADER_INDEX
                );
                if (status >= 200 && status < 300) {
                    DWORD available = 0;
                    do {
                        available = 0;
                        if (!WinHttpQueryDataAvailable(handle, &available)) {
                            break;
                        }
                        if (available == 0) {
                            ok = true;
                            break;
                        }
                        std::string chunk(available, '\0');
                        DWORD       read = 0;
                        if (!WinHttpReadData(handle, chunk.data(), available, &read)) {
                            break;
                        }
                        chunk.resize(read);
                        response += chunk;
                        if (response.size() > 1024 * 1024) {
                            break;
                        }
                    } while (available > 0);
                }
            }
            WinHttpCloseHandle(handle);
        }
        WinHttpCloseHandle(connect);
    }
    WinHttpCloseHandle(session);
    return ok;
}

} // namespace

bool get(std::string const& host, std::string const& path, std::string& response) {
    return request(host, path, L"GET", std::string{}, response);
}

bool postJson(std::string const& host, std::string const& path, std::string const& body, std::string& response) {
    return request(host, path, L"POST", body, response);
}

} // namespace easybot::http

#pragma once

#include <string>

namespace easybot::http {

// 简单的 WinHTTP 请求封装（阻塞调用，需在后台线程执行）
bool get(std::string const& host, std::string const& path, std::string& response);
bool postJson(std::string const& host, std::string const& path, std::string const& body, std::string& response);

} // namespace easybot::http

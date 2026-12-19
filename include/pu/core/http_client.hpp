// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "pu/core/cancel.hpp"

#include <boost/asio.hpp>
#include <chrono>
#include <functional>
#include <utility>
#include <string>
#include <vector>

namespace pu::http {

struct HttpBudgets {
  std::chrono::milliseconds connect{10000};
  std::chrono::milliseconds header_idle{30000};
  std::chrono::milliseconds write_idle{30000};
  std::chrono::milliseconds stream_idle{300000};
  std::chrono::milliseconds read_idle{30000};
};

using WriteCallback = std::function<size_t(char*, size_t)>;
using ResponseHeaderCallback = std::function<void(const std::string&, const std::string&)>;

inline std::string BearerHeader(const std::string& api_key) {
  return api_key.empty() ? std::string{} : "Authorization: Bearer " + api_key;
}

struct Response {
  unsigned status = 0;
  std::string body;
};

enum class HttpMethod { kGet, kPost };

class HttpClient {
 public:
  virtual ~HttpClient() = default;

  // Synchronous blocking interface: each call drives its own io_context,
  // suited for CLI and other synchronous callers.
  virtual unsigned StreamRequest(HttpMethod method, const std::string& url,
                                 const std::string& body,
                                 const std::vector<std::string>& headers,
                                 WriteCallback write_cb,
                                 CancelToken cancel_token = nullptr,
                                 ResponseHeaderCallback header_cb = nullptr) = 0;

  unsigned PostStream(const std::string& url, const std::string& body,
                      const std::vector<std::string>& headers, WriteCallback write_cb,
                      CancelToken cancel_token = nullptr,
                      ResponseHeaderCallback header_cb = nullptr) {
    return StreamRequest(HttpMethod::kPost, url, body, headers, std::move(write_cb),
                         cancel_token, std::move(header_cb));
  }

  virtual Response Get(const std::string& url, const std::vector<std::string>& headers) = 0;

  // Coroutine interface: the caller provides io_context, suspends at co_await
  // points without blocking the current thread. Suited for serve layer one
  // coroutine per connection, and runtime layer concurrent provider calls.
  virtual boost::asio::awaitable<Response> GetAsync(
      const std::string& url,
      const std::vector<std::string>& headers,
      boost::asio::io_context& ioc,
      CancelToken cancel_token = nullptr) = 0;

  virtual boost::asio::awaitable<Response> StreamRequestAsync(
      HttpMethod method, const std::string& url, const std::string& body,
      const std::vector<std::string>& headers,
      boost::asio::io_context& ioc,
      CancelToken cancel_token = nullptr,
      ResponseHeaderCallback header_cb = nullptr) = 0;
};

}  // namespace pu::http

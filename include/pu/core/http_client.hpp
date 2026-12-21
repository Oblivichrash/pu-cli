// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "pu/core/cancellation.hpp"

#include <boost/asio/awaitable.hpp>
#include <boost/asio/io_context.hpp>
#include <chrono>
#include <cstddef>
#include <functional>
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

std::string BearerHeader(const std::string& api_key);

struct Response {
  unsigned status = 0;
  std::string body;
};

enum class HttpMethod { kGet, kPost };

class HttpClient {
 public:
  virtual ~HttpClient() = default;

  unsigned StreamRequest(HttpMethod method, const std::string& url,
                         const std::string& body,
                         const std::vector<std::string>& headers,
                         std::function<size_t(char*, size_t)> write_cb,
                         CancellationToken cancel_token = CancellationToken::None(),
                         std::function<void(const std::string&, const std::string&)> header_cb = nullptr);

  unsigned PostStream(const std::string& url, const std::string& body,
                      const std::vector<std::string>& headers,
                      std::function<size_t(char*, size_t)> write_cb,
                      CancellationToken cancel_token = CancellationToken::None(),
                      std::function<void(const std::string&, const std::string&)> header_cb = nullptr);

  virtual Response Get(const std::string& url, const std::vector<std::string>& headers) = 0;

  virtual boost::asio::awaitable<Response> GetAsync(
      const std::string& url,
      const std::vector<std::string>& headers,
      boost::asio::io_context& ioc,
      CancellationToken cancel_token = CancellationToken::None()) = 0;

  // Success bodies are handed to write_cb as they arrive; the returned status is
  // the transport's answer. Failure bodies stay on the exception the client raises.
  virtual boost::asio::awaitable<unsigned> StreamRequestAsync(
      HttpMethod method, const std::string& url, const std::string& body,
      const std::vector<std::string>& headers,
      std::function<size_t(char*, size_t)> write_cb,
      boost::asio::io_context& ioc,
      CancellationToken cancel_token = CancellationToken::None(),
      std::function<void(const std::string&, const std::string&)> header_cb = nullptr) = 0;
};

}  // namespace pu::http

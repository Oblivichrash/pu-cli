// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "pu/core/cancellation.hpp"
#include "pu/core/error.hpp"
#include "pu/core/http_client.hpp"
#include <boost/asio.hpp>
#include <system_error>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace pu::tests {

class MockHttpClient : public pu::http::HttpClient {
 public:
  unsigned StreamRequest(pu::http::HttpMethod method, const std::string& url,
                         const std::string& body, const std::vector<std::string>& headers,
                         pu::http::WriteCallback write_cb,
                         pu::CancellationToken cancel_token = CancellationToken::None(),
                         pu::http::ResponseHeaderCallback = nullptr) override {
    Record(method, url, body, headers, cancel_token);
    Respond(url, body, headers, write_cb);
    return simulated_status;
  }

  pu::http::Response Get(const std::string& url,
                         const std::vector<std::string>& headers) override {
    last_url = url;
    last_headers = headers;
    last_get_url = url;
    if (simulate_get) return simulate_get(url, headers);
    throw std::system_error{pu::core::errc::invalid_request, "no Get response configured"};
  }

  boost::asio::awaitable<pu::http::Response> GetAsync(
      const std::string& url, const std::vector<std::string>& headers,
      boost::asio::io_context& ioc, pu::CancellationToken cancel_token = CancellationToken::None()) override {
    (void)ioc;
    (void)cancel_token;
    last_url = url;
    last_headers = headers;
    last_get_url = url;
    if (simulate_get) co_return simulate_get(url, headers);
    co_return pu::http::Response{200, {}};
  }

  boost::asio::awaitable<pu::http::Response> StreamRequestAsync(
      pu::http::HttpMethod method, const std::string& url, const std::string& body,
      const std::vector<std::string>& headers, boost::asio::io_context& ioc,
      pu::CancellationToken cancel_token = CancellationToken::None(),
      pu::http::ResponseHeaderCallback = nullptr) override {
    (void)ioc;
    Record(method, url, body, headers, cancel_token);
    std::string streamed;
    Respond(url, body, headers, [&](char* ptr, std::size_t size) {
      streamed.append(ptr, size);
      return size;
    });
    if (simulated_status >= 400) {
      throw std::system_error{pu::core::errc::invalid_request, "mock HTTP status " + std::to_string(simulated_status)};
    }
    co_return pu::http::Response{simulated_status, std::move(streamed)};
  }

  pu::http::HttpMethod last_method = pu::http::HttpMethod::kPost;
  std::string last_url;
  std::string last_body;
  std::vector<std::string> last_headers;
  pu::CancellationToken last_cancel_token;
  std::string last_get_url;
  unsigned simulated_status = 200;
  std::function<pu::http::Response(const std::string&, const std::vector<std::string>&)>
      simulate_get;
  std::function<void(const std::string&, const std::string&, const std::vector<std::string>&,
                     pu::http::WriteCallback)>
      simulate_response;
  bool throw_from_async = false;

 private:
  void Record(pu::http::HttpMethod method, const std::string& url, const std::string& body,
              const std::vector<std::string>& headers, pu::CancellationToken cancel_token) {
    last_method = method;
    last_url = url;
    last_body = body;
    last_headers = headers;
    last_cancel_token = cancel_token;
  }

  void Respond(const std::string& url, const std::string& body,
               const std::vector<std::string>& headers, pu::http::WriteCallback write_cb) {
    try {
      if (simulate_response) {
        simulate_response(url, body, headers, write_cb);
        return;
      }
    } catch (...) {
      if (!throw_from_async) throw;
    }
    static std::string empty_data_event = "data: {}\n\n";
    write_cb(empty_data_event.data(), empty_data_event.size());
  }
};

inline std::pair<std::shared_ptr<MockHttpClient>, MockHttpClient*> MakeMockHttpClient() {
  auto mock = std::make_shared<MockHttpClient>();
  auto* ptr = mock.get();
  return {std::move(mock), ptr};
}

}  // namespace pu::tests

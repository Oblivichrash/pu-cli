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

  boost::asio::awaitable<unsigned> StreamRequestAsync(
      pu::http::HttpMethod method, const std::string& url, const std::string& body,
      const std::vector<std::string>& headers, std::function<size_t(char*, size_t)> write_cb,
      boost::asio::io_context& ioc, pu::CancellationToken cancel_token = CancellationToken::None(),
      std::function<void(const std::string&, const std::string&)> = nullptr) override {
    (void)ioc;
    Record(method, url, body, headers, cancel_token);
    Respond(url, body, headers, write_cb);
    co_return simulated_status;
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
                     std::function<size_t(char*, size_t)>)>
      simulate_response;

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
               const std::vector<std::string>& headers, std::function<size_t(char*, size_t)> write_cb) {
    try {
      if (simulate_response) {
        simulate_response(url, body, headers, write_cb);
        return;
      }
    } catch (...) {
      throw;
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

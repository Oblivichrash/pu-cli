// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "pu/core/cancel.hpp"
#include "pu/core/http_client.hpp"

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast.hpp>
#include <boost/beast/ssl.hpp>

#include <functional>
#include <string>

namespace pu::http {

namespace beast = boost::beast;
namespace net = boost::asio;
using tcp = net::ip::tcp;

class BeastHttpClient : public HttpClient {
 public:
  explicit BeastHttpClient(HttpBudgets budgets = {});
  ~BeastHttpClient() override = default;

  BeastHttpClient(const BeastHttpClient&) = delete;
  BeastHttpClient& operator=(const BeastHttpClient&) = delete;

  unsigned StreamRequest(HttpMethod method, const std::string& url, const std::string& body,
                         const std::vector<std::string>& headers, WriteCallback write_cb,
                         CancelToken cancel_token = nullptr,
                         ResponseHeaderCallback header_cb = nullptr) override;

  Response Get(const std::string& url, const std::vector<std::string>& headers) override;

  // Coroutine interface: the caller provides io_context, suspends at co_await
  // points.
  boost::asio::awaitable<Response> GetAsync(
      const std::string& url,
      const std::vector<std::string>& headers,
      boost::asio::io_context& ioc,
      CancelToken cancel_token = nullptr) override;

  boost::asio::awaitable<Response> StreamRequestAsync(
      HttpMethod method, const std::string& url, const std::string& body,
      const std::vector<std::string>& headers,
      boost::asio::io_context& ioc,
      CancelToken cancel_token = nullptr,
      ResponseHeaderCallback header_cb = nullptr) override;

  void SetInterruptChecker(std::function<bool()> checker);
  void AddTrustedCertificate(const std::string& pem);

 private:
  void CheckCancel(CancelToken token) const;

  net::ssl::context ssl_ctx_;
  HttpBudgets budgets_;
  std::function<bool()> interrupt_checker_;
};

}  // namespace pu::http

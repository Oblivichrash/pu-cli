// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "pu/core/http_client.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/ssl/context.hpp>

#include <functional>

namespace pu::http {

class BeastHttpClient final : public HttpClient {
 public:
  explicit BeastHttpClient(HttpBudgets budgets = {});
  ~BeastHttpClient() override = default;

  BeastHttpClient(const BeastHttpClient&) = delete;
  BeastHttpClient& operator=(const BeastHttpClient&) = delete;

  Response Get(const std::string& url, const std::vector<std::string>& headers) override;

  boost::asio::awaitable<Response> GetAsync(
      const std::string& url,
      const std::vector<std::string>& headers,
      boost::asio::io_context& ioc,
      CancellationToken cancel_token = CancellationToken::None()) override;

  boost::asio::awaitable<unsigned> StreamRequestAsync(
      HttpMethod method, const std::string& url, const std::string& body,
      const std::vector<std::string>& headers, std::function<size_t(char*, size_t)> write_cb,
      boost::asio::io_context& ioc,
      CancellationToken cancel_token = CancellationToken::None(),
      std::function<void(const std::string&, const std::string&)> header_cb = nullptr) override;

  void SetInterruptChecker(std::function<bool()> checker);
  void AddTrustedCertificate(const std::string& pem);

 private:
  void CheckCancel(CancellationToken token) const;

  boost::asio::ssl::context ssl_ctx_;
  HttpBudgets budgets_;
  std::function<bool()> interrupt_checker_;
};

}  // namespace pu::http

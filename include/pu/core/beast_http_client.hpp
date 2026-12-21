// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "pu/core/cancellation.hpp"
#include "pu/core/http_client.hpp"

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast.hpp>
#include <boost/beast/ssl.hpp>

#include <functional>
#include <string>
#include <vector>

namespace pu::http {

namespace beast = boost::beast;
namespace net = boost::asio;
using tcp = net::ip::tcp;

class BeastHttpClient final : public HttpClient {
 public:
  explicit BeastHttpClient(HttpBudgets budgets = {});
  ~BeastHttpClient() override = default;

  BeastHttpClient(const BeastHttpClient&) = delete;
  BeastHttpClient& operator=(const BeastHttpClient&) = delete;

  unsigned StreamRequest(HttpMethod method, const std::string& url, const std::string& body,
                         const std::vector<std::string>& headers, WriteCallback write_cb,
                         CancellationToken cancel_token = CancellationToken::None(),
                         ResponseHeaderCallback header_cb = nullptr) override;

  Response Get(const std::string& url, const std::vector<std::string>& headers) override;

  boost::asio::awaitable<Response> GetAsync(
      const std::string& url,
      const std::vector<std::string>& headers,
      boost::asio::io_context& ioc,
      CancellationToken cancel_token = CancellationToken::None()) override;

  boost::asio::awaitable<Response> StreamRequestAsync(
      HttpMethod method, const std::string& url, const std::string& body,
      const std::vector<std::string>& headers,
      boost::asio::io_context& ioc,
      CancellationToken cancel_token = CancellationToken::None(),
      ResponseHeaderCallback header_cb = nullptr) override;

  void SetInterruptChecker(std::function<bool()> checker);
  void AddTrustedCertificate(const std::string& pem);

 private:
  void CheckCancel(CancellationToken token) const;

  net::ssl::context ssl_ctx_;
  HttpBudgets budgets_;
  std::function<bool()> interrupt_checker_;
};

}  // namespace pu::http

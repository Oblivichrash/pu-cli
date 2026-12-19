// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "pu/core/cancellation.hpp"
#include "pu/core/http_client.hpp"

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast.hpp>
#include <boost/beast/ssl.hpp>

#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

namespace pu::http {

namespace beast = boost::beast;
namespace net = boost::asio;
using tcp = net::ip::tcp;

// Connection pool configuration
struct PoolConfig {
  std::chrono::seconds idle_timeout{30};
  std::chrono::seconds max_lifetime{300};
  std::size_t max_per_host{8};
};

class BeastHttpClient final : public HttpClient {
 public:
  explicit BeastHttpClient(HttpBudgets budgets = {}, PoolConfig pool_config = {});
  ~BeastHttpClient() override = default;

  BeastHttpClient(const BeastHttpClient&) = delete;
  BeastHttpClient& operator=(const BeastHttpClient&) = delete;

  unsigned StreamRequest(HttpMethod method, const std::string& url, const std::string& body,
                         const std::vector<std::string>& headers, WriteCallback write_cb,
                         CancellationToken cancel_token = CancellationToken::None(),
                         ResponseHeaderCallback header_cb = nullptr) override;

  Response Get(const std::string& url, const std::vector<std::string>& headers) override;

  // Coroutine interface with CancellationToken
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

  // Connection pool management
  void PruneConnectionPool();

 private:
  struct PoolKey {
    std::string host;
    std::string port;
    bool use_ssl;

    bool operator==(const PoolKey& other) const {
      return host == other.host && port == other.port && use_ssl == other.use_ssl;
    }
  };

  struct PoolKeyHash {
    std::size_t operator()(const PoolKey& k) const noexcept {
      std::size_t h = std::hash<std::string>{}(k.host);
      h ^= std::hash<std::string>{}(k.port) + 0x9e3779b9 + (h << 6) + (h >> 2);
      h ^= std::hash<bool>{}(k.use_ssl) + 0x9e3779b9 + (h << 6) + (h >> 2);
      return h;
    }
  };

  struct PooledConnection {
    std::variant<
        std::monostate,
        boost::beast::tcp_stream,
        boost::beast::ssl_stream<boost::beast::tcp_stream>>
        stream;
    std::chrono::steady_clock::time_point last_used;
    bool in_use = false;
  };

  class ConnectionPool {
   public:
    explicit ConnectionPool(std::chrono::seconds idle_timeout = std::chrono::seconds(30),
                            std::chrono::seconds max_lifetime = std::chrono::seconds(300),
                            std::size_t max_per_host = 8)
        : idle_timeout_(idle_timeout), max_lifetime_(max_lifetime), max_per_host_(max_per_host) {}

    std::shared_ptr<PooledConnection> Acquire(const PoolKey& key,
                                              boost::asio::io_context& ioc,
                                              net::ssl::context& ssl_ctx);

    void Release(const PoolKey& key, std::shared_ptr<PooledConnection> conn);

    void PruneExpired();

   private:
    std::chrono::seconds idle_timeout_;
    std::chrono::seconds max_lifetime_;
    std::size_t max_per_host_;

    mutable std::mutex mutex_;
    std::unordered_map<PoolKey, std::vector<std::shared_ptr<PooledConnection>>, PoolKeyHash>
        pools_;
  };

  void CheckCancel(CancellationToken token) const;

  net::ssl::context ssl_ctx_;
  HttpBudgets budgets_;
  PoolConfig pool_config_;
  ConnectionPool pool_;
  std::function<bool()> interrupt_checker_;
};

}  // namespace pu::http

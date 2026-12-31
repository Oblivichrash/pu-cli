// SPDX-License-Identifier: GPL-3.0-only


#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include <boost/asio.hpp>

#include <chrono>
#include <exception>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "pu/core/beast_http_client.hpp"
#include "pu/core/error.hpp"
#include "pu/core/http_client.hpp"
#include "pu/core/retry.hpp"

#include <boost/beast/core/error.hpp>

namespace {

namespace net = boost::asio;
using tcp = net::ip::tcp;

class SilentServer {
 public:
  explicit SilentServer(bool send_headers = false) : send_headers_(send_headers) {
    acceptor_.open(tcp::v4());
    acceptor_.set_option(net::socket_base::reuse_address(true));
    acceptor_.bind(tcp::endpoint(net::ip::make_address("127.0.0.1"), 0));
    acceptor_.listen();
    port_ = acceptor_.local_endpoint().port();
    thread_ = std::thread([this] {
      while (true) {
        tcp::socket socket(acceptor_.get_executor());
        boost::system::error_code ec;
        acceptor_.accept(socket, ec);
        if (ec) return;
        if (send_headers_) {
          static constexpr std::string_view headers =
              "HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n";
          net::write(socket, net::buffer(headers.data(), headers.size()), ec);
          if (ec) return;
        }
        accepted_.push_back(std::move(socket));
      }
    });
  }

  ~SilentServer() {
    boost::system::error_code ec;
    acceptor_.close(ec);
    tcp::socket wake(acceptor_.get_executor());
    wake.connect(tcp::endpoint(net::ip::make_address("127.0.0.1"), port_), ec);
    if (thread_.joinable()) thread_.join();
  }

  SilentServer(const SilentServer&) = delete;
  SilentServer& operator=(const SilentServer&) = delete;

  std::string Url() const { return "http://127.0.0.1:" + std::to_string(port_); }

 private:
  net::io_context ioc_;
  tcp::acceptor acceptor_{ioc_};
  std::thread thread_;
  std::vector<tcp::socket> accepted_;
  std::uint16_t port_ = 0;
  bool send_headers_ = false;
};

pu::http::HttpBudgets ShortBudgets() {
  return pu::http::HttpBudgets{.connect = std::chrono::milliseconds(50),
                               .header_idle = std::chrono::milliseconds(50),
                               .write_idle = std::chrono::milliseconds(50),
                               .stream_idle = std::chrono::milliseconds(50),
                               .read_idle = std::chrono::milliseconds(50)};
}

template <typename Operation>
void RunExpectCode(Operation&& operation, const std::error_code& expected,
                   std::chrono::milliseconds limit = std::chrono::seconds(1)) {
  net::io_context ioc;
  std::exception_ptr failure;
  net::co_spawn(ioc,
                [&]() -> net::awaitable<void> {
                  try {
                    co_await operation(ioc);
                  } catch (...) {
                    failure = std::current_exception();
                  }
                  co_return;
                },
                net::detached);
  ioc.run_for(limit);
  ioc.restart();
  ioc.run_for(std::chrono::milliseconds(1));
  ioc.stop();

  REQUIRE(failure != nullptr);
  try {
    std::rethrow_exception(failure);
  } catch (const std::system_error& e) {
    CHECK(e.code() == expected);
  }
}

}  // namespace

TEST_CASE("A read from an address that never answers comes back instead of hanging", "[http][deadline]") {
  SilentServer server;
  pu::http::BeastHttpClient client(
      pu::http::HttpBudgets{.connect = std::chrono::milliseconds(50),
                            .stream_idle = std::chrono::milliseconds(50),
                            .read_idle = std::chrono::milliseconds(50)});

  const auto start = std::chrono::steady_clock::now();
  REQUIRE_THROWS_AS(client.Get(server.Url() + "/models", {}), std::system_error);
  const auto elapsed = std::chrono::steady_clock::now() - start;

  CHECK(elapsed < std::chrono::seconds(2));
  CHECK(elapsed >= std::chrono::milliseconds(10));
}

TEST_CASE("A response that sends headers but no body times out", "[http][deadline]") {
  SilentServer server(true);
  pu::http::BeastHttpClient client(ShortBudgets());

  try {
    client.PostStream(server.Url() + "/chat", "{}", {}, [](char*, std::size_t) { return 0; });
    FAIL("expected the response to time out");
  } catch (const std::system_error& e) {
    INFO(e.what());
    CHECK(e.code() == boost::system::error_code(boost::beast::error::timeout));
    CHECK(pu::core::IsTimeout(e.code()));
    const std::string message = e.what();
    CHECK(message.find("HTTP response body failed: ") == 0);
    CHECK(message.find(boost::system::error_code(boost::beast::error::timeout).message()) !=
          std::string::npos);
  }
}

TEST_CASE("A peer that stops reading the request times out", "[http][deadline]") {
  SilentServer server;
  pu::http::BeastHttpClient client(ShortBudgets());
  const std::string body(16 * 1024 * 1024, 'x');

  try {
    client.PostStream(server.Url() + "/chat", body, {}, [](char*, std::size_t) { return 0; });
    FAIL("expected the request to time out");
  } catch (const std::system_error& e) {
    INFO(e.what());
    CHECK(e.code() == boost::system::error_code(boost::beast::error::timeout));
    CHECK(pu::core::IsTimeout(e.code()));
    const std::string message = e.what();
    CHECK(message.find("HTTP ") == 0);
    CHECK(message.find(boost::system::error_code(boost::beast::error::timeout).message()) !=
          std::string::npos);
  }
}

TEST_CASE("An async read from an address that never answers times out", "[http][deadline][async]") {
  SilentServer server;
  pu::http::BeastHttpClient client(ShortBudgets());

  RunExpectCode(
      [&](net::io_context& ioc) -> net::awaitable<void> {
        co_await client.GetAsync(server.Url() + "/models", {}, ioc);
      },
      boost::system::error_code(boost::beast::error::timeout));
}

TEST_CASE("An async stream from an address that never answers times out", "[http][deadline][async]") {
  SilentServer server;
  pu::http::BeastHttpClient client(ShortBudgets());

  RunExpectCode(
      [&](net::io_context& ioc) -> net::awaitable<void> {
        co_await client.StreamRequestAsync(pu::http::HttpMethod::kPost, server.Url() + "/chat",
                                           "{}", {}, [](char*, std::size_t) { return 0; }, ioc);
      },
      boost::system::error_code(boost::beast::error::timeout));
}

TEST_CASE("An async write to a peer that never reads times out", "[http][deadline][async]") {
  SilentServer server;
  pu::http::BeastHttpClient client(ShortBudgets());
  const std::string body(16 * 1024 * 1024, 'x');

  RunExpectCode(
      [&](net::io_context& ioc) -> net::awaitable<void> {
        co_await client.StreamRequestAsync(pu::http::HttpMethod::kPost, server.Url() + "/chat",
                                           body, {}, [](char*, std::size_t) { return 0; }, ioc);
      },
      boost::system::error_code(boost::beast::error::timeout));
}

TEST_CASE("An async GET started after cancellation reports cancellation", "[http][cancel][async]") {
  pu::http::BeastHttpClient client;
  auto source = pu::MakeCancellationSource();
  source.Request();

  RunExpectCode(
      [&](net::io_context& ioc) -> net::awaitable<void> {
        co_await client.GetAsync("http://127.0.0.1:1/models", {}, ioc, source.Token());
      },
      pu::core::errc::cancelled);
}

TEST_CASE("An async stream started after cancellation reports cancellation", "[http][cancel][async]") {
  pu::http::BeastHttpClient client;
  auto source = pu::MakeCancellationSource();
  source.Request();

  RunExpectCode(
      [&](net::io_context& ioc) -> net::awaitable<void> {
        co_await client.StreamRequestAsync(pu::http::HttpMethod::kPost,
                                           "http://127.0.0.1:1/chat", "{}", {},
                                           [](char*, std::size_t) { return 0; }, ioc,
                                           source.Token());
      },
      pu::core::errc::cancelled);
}

TEST_CASE("An interrupted async GET reports the signal", "[http][cancel][async]") {
  pu::http::BeastHttpClient client;
  client.SetInterruptChecker([] { return true; });

  RunExpectCode(
      [&](net::io_context& ioc) -> net::awaitable<void> {
        co_await client.GetAsync("http://127.0.0.1:1/models", {}, ioc);
      },
      pu::core::errc::interrupted);
}

TEST_CASE("An interrupted async stream reports the signal", "[http][cancel][async]") {
  pu::http::BeastHttpClient client;
  client.SetInterruptChecker([] { return true; });

  RunExpectCode(
      [&](net::io_context& ioc) -> net::awaitable<void> {
        co_await client.StreamRequestAsync(pu::http::HttpMethod::kPost,
                                           "http://127.0.0.1:1/chat", "{}", {},
                                           [](char*, std::size_t) { return 0; }, ioc);
      },
      pu::core::errc::interrupted);
}

// SPDX-License-Identifier: GPL-3.0-only


#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include <boost/asio.hpp>

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "pu/core/beast_http_client.hpp"
#include "pu/core/http_client.hpp"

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

TEST_CASE("A response that sends headers but no body names the body deadline", "[http][deadline]") {
  SilentServer server(true);
  pu::http::BeastHttpClient client(
      pu::http::HttpBudgets{.connect = std::chrono::milliseconds(50),
                            .header_idle = std::chrono::milliseconds(50),
                            .write_idle = std::chrono::milliseconds(50),
                            .stream_idle = std::chrono::milliseconds(50),
                            .read_idle = std::chrono::milliseconds(50)});

  try {
    client.PostStream(server.Url() + "/chat", "{}", {}, [](char*, std::size_t) { return 0; });
    FAIL("expected the response body to time out");
  } catch (const std::system_error& e) {
    INFO(e.what());
    CHECK(std::string(e.what()).find("response body timed out after 50ms") != std::string::npos);
  }
}

TEST_CASE("A peer that stops reading the request names the write deadline", "[http][deadline]") {
  SilentServer server;
  pu::http::BeastHttpClient client(
      pu::http::HttpBudgets{.connect = std::chrono::milliseconds(50),
                            .header_idle = std::chrono::milliseconds(50),
                            .write_idle = std::chrono::milliseconds(50),
                            .stream_idle = std::chrono::milliseconds(50),
                            .read_idle = std::chrono::milliseconds(50)});
  const std::string body(16 * 1024 * 1024, 'x');

  try {
    client.PostStream(server.Url() + "/chat", body, {}, [](char*, std::size_t) { return 0; });
    FAIL("expected the request write to time out");
  } catch (const std::system_error& e) {
    CHECK(std::string(e.what()).find("request write timed out after 50ms") != std::string::npos);
  }
}

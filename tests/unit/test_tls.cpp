// SPDX-License-Identifier: GPL-3.0-only
#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast.hpp>
#include <boost/beast/ssl.hpp>

#include <fstream>
#include <sstream>
#include <string>
#include <thread>

#include "pu/error/classify.hpp"
#include "pu/core/beast_http_client.hpp"

namespace beast = boost::beast;
namespace net = boost::asio;
namespace ssl = boost::asio::ssl;
using tcp = net::ip::tcp;

namespace {

std::string ReadTlsFixture(const std::string& name) {
  std::ifstream file(std::string(PU_FIXTURES_DIR) + "/tls/" + name, std::ios::binary);
  REQUIRE(file.is_open());
  std::ostringstream buffer;
  buffer << file.rdbuf();
  return buffer.str();
}

class TlsServer {
 public:
  TlsServer() : ctx_(ssl::context::tls_server) {
    ctx_.use_certificate_chain_file(std::string(PU_FIXTURES_DIR) + "/tls/localhost.crt");
    ctx_.use_private_key_file(std::string(PU_FIXTURES_DIR) + "/tls/localhost.key",
                              ssl::context::file_format::pem);
    acceptor_.open(tcp::v4());
    acceptor_.set_option(net::socket_base::reuse_address(true));
    acceptor_.bind(tcp::endpoint(net::ip::make_address("127.0.0.1"), 0));
    acceptor_.listen();
    port_ = acceptor_.local_endpoint().port();
    thread_ = std::thread([this] { Serve(); });
  }

  ~TlsServer() {
    boost::system::error_code ec;
    acceptor_.close(ec);
    tcp::socket wake(acceptor_.get_executor());
    wake.connect(tcp::endpoint(net::ip::make_address("127.0.0.1"), port_), ec);
    if (thread_.joinable()) thread_.join();
  }

  TlsServer(const TlsServer&) = delete;
  TlsServer& operator=(const TlsServer&) = delete;

  std::uint16_t Port() const { return port_; }
  std::string Url() const { return "https://localhost:" + std::to_string(port_) + "/"; }

 private:
  void Serve() {
    tcp::socket socket(acceptor_.get_executor());
    boost::system::error_code ec;
    acceptor_.accept(socket, ec);
    if (ec) return;
    Answer(std::move(socket));
  }

  void Answer(tcp::socket socket) {
    try {
      ssl::stream<tcp::socket> stream(std::move(socket), ctx_);
      stream.handshake(ssl::stream_base::server);
      beast::flat_buffer buffer;
      beast::http::request<beast::http::string_body> req;
      beast::http::read(stream, buffer, req);
      beast::http::response<beast::http::string_body> res{beast::http::status::ok, req.version()};
      res.set(beast::http::field::content_type, "text/plain");
      res.body() = "ok";
      res.prepare_payload();
      beast::http::write(stream, res);
      stream.shutdown();
    } catch (const std::exception&) {
    }
  }

  net::io_context ioc_;
  ssl::context ctx_;
  tcp::acceptor acceptor_{ioc_};
  std::thread thread_;
  std::uint16_t port_ = 0;
};

}  // namespace

TEST_CASE("An https request verifies the certificate against the requested address", "[tls]") {
  TlsServer server;
  pu::http::BeastHttpClient client;
  client.AddTrustedCertificate(ReadTlsFixture("localhost.crt"));

  const pu::http::Response response = client.Get(server.Url(), {});
  REQUIRE(response.status == 200);
  REQUIRE(response.body == "ok");
}

TEST_CASE("An https request refuses a certificate for another address", "[tls]") {
  TlsServer server;
  pu::http::BeastHttpClient client;
  client.AddTrustedCertificate(ReadTlsFixture("localhost.crt"));

  const std::string url = "https://127.0.0.1:" + std::to_string(server.Port()) + "/";
  REQUIRE_THROWS_AS(client.Get(url, {}), std::system_error);
}

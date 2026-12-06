// SPDX-License-Identifier: GPL-3.0-only


#include "pu/app/cli.hpp"

#include "serve/serve_internal.hpp"

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/websocket.hpp>
#include <spdlog/spdlog.h>

#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include "pu/config/serve_registry.hpp"
#include "pu/core/platform.hpp"
#include "pu/runtime/runtime.hpp"

namespace pu::cli {
namespace {

namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
namespace net = boost::asio;
using tcp = net::ip::tcp;

using serve::detail::DispatchHttpRequest;
using serve::detail::PeerAddress;
using serve::detail::SessionRunner;
using serve::detail::WebSocketConnection;

bool NamesADestination(const std::string& bind_address) {
  return !bind_address.empty() && bind_address != "0.0.0.0" && bind_address != "::" &&
         bind_address != "[::]";
}

bool IsLoopbackBind(const std::string& bind_address) {
  boost::system::error_code ec;
  const auto address = net::ip::make_address(bind_address, ec);
  return !ec && address.is_loopback();
}

bool ExposeAllowed() {
  const char* value = std::getenv("PU_SERVE_ALLOW_EXPOSE");
  return value != nullptr && std::string(value) == "1";
}

}  // namespace

int RunServe(const std::string& bind_address, std::uint16_t port, Runtime& runtime) {
  if (!IsLoopbackBind(bind_address) && !ExposeAllowed()) {
    spdlog::error("refusing to bind {} for unauthenticated pu serve; set PU_SERVE_ALLOW_EXPOSE=1 to expose it behind a TLS proxy or VPN", bind_address);
    return 1;
  }

  try {
    runtime.Initialize();
  } catch (const std::exception& e) {
    spdlog::error("{}", e.what());
    return 1;
  }

  net::io_context ioc;
  std::uint16_t bound_port = port;
  const tcp::endpoint listen_endpoint(net::ip::make_address(bind_address), port);
  tcp::acceptor acceptor(ioc);
  {
    beast::error_code open_ec;
    acceptor.open(listen_endpoint.protocol(), open_ec);
    if (open_ec) {
      spdlog::error("Cannot open {}:{}: {}", bind_address, port, open_ec.message());
      return 1;
    }
    acceptor.set_option(net::socket_base::reuse_address(true), open_ec);
    if (open_ec) spdlog::warn("Cannot set reuse_address: {}", open_ec.message());
    acceptor.bind(listen_endpoint, open_ec);
    if (open_ec) {
      spdlog::error("Cannot bind {}:{}: {}", bind_address, port, open_ec.message());
      return 1;
    }
    acceptor.listen(net::socket_base::max_listen_connections, open_ec);
    if (open_ec) {
      spdlog::error("Cannot listen on {}:{}: {}", bind_address, port, open_ec.message());
      return 1;
    }
    bound_port = acceptor.local_endpoint(open_ec).port();
    if (open_ec) bound_port = port;
  }

  if (NamesADestination(bind_address)) {
    spdlog::info("pu serve listening on http://{}:{}", bind_address, bound_port);
    spdlog::info("WebSocket endpoint: ws://{}:{}/ws", bind_address, bound_port);
  } else {
    spdlog::info("pu serve listening on port {} on every interface", bound_port);
    spdlog::info("Open http://<this machine's address>:{}/ in a browser", bound_port);
    spdlog::info("The page names this server by the address you reached it on, not by {}",
                 bind_address);
  }
  spdlog::info("Workspace: {}", runtime.WorkspaceRoot().string());

  std::mutex io_mutex;
  config::ServeRecord serve_record;
  serve_record.directory = runtime.WorkspaceRoot().string();
  serve_record.bind = bind_address;
  serve_record.port = bound_port;
  serve_record.pid = platform::CurrentProcessId();
  serve_record.started = platform::ProcessStartToken(serve_record.pid);
  config::RegisterServeRecord(serve_record);
  auto runner = std::make_shared<SessionRunner>(runtime);

  std::function<void(beast::error_code, tcp::socket)> do_accept = [&](beast::error_code ec,
                                                                      tcp::socket socket) {
    if (ec) {
      if (ec != net::error::operation_aborted) spdlog::warn("Accept error: {}", ec.message());
      return;
    }

    auto strand = net::make_strand(ioc);
    const std::string peer = PeerAddress(socket, ec);
    auto conn = std::make_shared<WebSocketConnection>(std::move(socket), strand, runtime, *runner);
    auto buffer = std::make_shared<beast::flat_buffer>();
    constexpr std::size_t kMaxRequestBodyBytes = 8u << 20;
    auto parser = std::make_shared<http::request_parser<http::string_body>>();
    parser->body_limit(kMaxRequestBodyBytes);
    auto header_timer =
        std::make_shared<net::steady_timer>(strand, std::chrono::seconds(30));
    header_timer->async_wait(net::bind_executor(strand, [conn, header_timer](beast::error_code ec) {
      if (ec) return;  // cancelled once the headers arrived
      spdlog::warn("HTTP header timed out");
      conn->Close();
    }));
    http::async_read(
        conn->mutable_socket(), *buffer, *parser,
        net::bind_executor(strand, [&runtime, &io_mutex, runner, strand, conn, buffer, parser,
                                    header_timer, peer, bound_port](beast::error_code ec,
                                                                         std::size_t) {
          header_timer->cancel();
          if (ec == http::error::body_limit) {
            auto too_large = std::make_shared<http::response<http::string_body>>(
                http::status::payload_too_large, 11u);
            too_large->set(http::field::content_type, "application/json");
            too_large->body() = R"({"error":"That request is larger than this server accepts"})";
            too_large->prepare_payload();
            http::async_write(conn->mutable_socket(), *too_large,
                              net::bind_executor(strand, [conn, too_large](beast::error_code,
                                                                           std::size_t) {
                                conn->Close();
                              }));
            return;
          }
          if (ec) {
            spdlog::warn("HTTP read error: {}", ec.message());
            conn->Close();
            return;
          }
          auto req = std::make_shared<http::request<http::string_body>>(parser->release());
          try {
            if (websocket::is_upgrade(*req)) {
              conn->Start(std::move(*req));
              return;
            }
            auto res = std::make_shared<http::response<http::string_body>>();
            DispatchHttpRequest(runtime, io_mutex, std::move(*req), *res, peer, bound_port);
            http::async_write(
                conn->mutable_socket(), *res,
                net::bind_executor(strand, [conn, res](beast::error_code write_ec, std::size_t) {
                  if (write_ec) spdlog::warn("HTTP write error: {}", write_ec.message());
                  conn->Close();
                }));
          } catch (const std::exception& e) {
            spdlog::error("request failed: {}", e.what());
            conn->Close();
          }
        }));

    acceptor.async_accept(ioc, do_accept);
  };

  acceptor.async_accept(ioc, do_accept);
  std::thread ioc_thread([&] {
    for (;;) {
      try {
        ioc.run();
        return;
      } catch (const std::exception& e) {
        spdlog::error("connection handler failed: {}", e.what());
      } catch (...) {
        spdlog::error("connection handler failed with a value that is not an exception");
      }
    }
  });

  while (!pu::platform::ShutdownRequested()) {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
  }

  {
    beast::error_code ec;
    acceptor.close(ec);
  }
  ioc.stop();
  if (ioc_thread.joinable()) ioc_thread.join();
  runner->Stop();
  config::UnregisterServeRecord(platform::CurrentProcessId());

  runtime.Shutdown();
  return 0;
}

}  // namespace pu::cli

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <catch2/catch_test_macros.hpp>

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/json.hpp>
#include <spdlog/spdlog.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <thread>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "pu/app/cli.hpp"
#include "pu/core/platform.hpp"
#include "pu/runtime/runtime.hpp"
#include "tests/mocks/test_helpers.hpp"

namespace pu::tests {

namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;
namespace fs = std::filesystem;
using tcp = net::ip::tcp;

inline constexpr const char* kServeHost = "127.0.0.1";

// Winsock counts its starts and its stops. A harness that stops as many times as it starts drops
// the count to zero the moment two of these calls are in flight at once, and takes every other
// socket in the process down with it -- so the process starts Winsock once, here, and every call
// below only borrows it.
class WinsockSession {
 public:
  static bool Ready() {
    static const WinsockSession session;
    return session.ok_;
  }

 private:
  WinsockSession() {
#ifdef _WIN32
    WSADATA wsa;
    ok_ = WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
#endif
  }
  ~WinsockSession() = default;

  bool ok_ = true;
};

inline int FindFreePort() {
#ifdef _WIN32
  if (!WinsockSession::Ready()) return 0;
  SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
  if (s == INVALID_SOCKET) return 0;
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = 0;
  if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
    closesocket(s);
    return 0;
  }
  int len = sizeof(addr);
  if (getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len) == SOCKET_ERROR) {
    closesocket(s);
    return 0;
  }
  int port = ntohs(addr.sin_port);
  closesocket(s);
  return port;
#else
  int s = socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0) return 0;
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = 0;
  if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
    close(s);
    return 0;
  }
  socklen_t len = sizeof(addr);
  if (getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len) != 0) {
    close(s);
    return 0;
  }
  int port = ntohs(addr.sin_port);
  close(s);
  return port;
#endif
}

inline bool WaitForPort(const std::string& address, int port, int timeout_ms) {
  auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  if (!WinsockSession::Ready()) return false;
  while (std::chrono::steady_clock::now() < deadline) {
#ifdef _WIN32
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) return false;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<u_short>(port));
    inet_pton(AF_INET, address.c_str(), &addr.sin_addr);
    int result = connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    closesocket(s);
    if (result == 0) return true;
#else
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return false;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    inet_pton(AF_INET, address.c_str(), &addr.sin_addr);
    int result = connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    close(s);
    if (result == 0) return true;
#endif
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
  }
  return false;
}

class FakeHttpServer {
 public:
  using Responder =
      std::function<http::response<http::string_body>(const http::request<http::string_body>&)>;

  FakeHttpServer(unsigned status, std::string body, int response_delay_ms = 0)
      : FakeHttpServer(
            [status, body = std::move(body)](const http::request<http::string_body>&) {
              http::response<http::string_body> res;
              res.result(static_cast<http::status>(status));
              res.set(http::field::content_type, "application/json");
              res.body() = body;
              res.prepare_payload();
              return res;
            },
            response_delay_ms) {}

  explicit FakeHttpServer(Responder responder, int response_delay_ms = 0)
      : responder_(std::make_shared<Responder>(std::move(responder))),
        response_delay_ms_(response_delay_ms),
        requests_(std::make_shared<std::atomic<int>>(0)) {
    ioc_ = std::make_shared<net::io_context>();
    acceptor_ = std::make_shared<tcp::acceptor>(
        *ioc_, tcp::endpoint(net::ip::make_address("127.0.0.1"), 0));
    port_ = acceptor_->local_endpoint().port();
    REQUIRE(port_ > 0);

    Accept();
    server_thread_ = std::thread([this] { ioc_->run(); });
    REQUIRE(WaitForPort("127.0.0.1", port_, 10000));
  }

  ~FakeHttpServer() { Stop(); }

  FakeHttpServer(const FakeHttpServer&) = delete;
  FakeHttpServer& operator=(const FakeHttpServer&) = delete;

  int Port() const { return port_; }

  int Requests() const { return requests_->load(); }

  void Stop() {
    if (stop_requested_.exchange(true)) return;
    if (server_thread_.joinable()) {
      ioc_->stop();
      server_thread_.join();
    }
    // The per-connection threads are joined, not detached: one still running when the
    // process leaves main would call std::terminate on exit.
    for (std::thread& t : TakeConnections()) if (t.joinable()) t.join();
  }

 private:
  std::vector<std::thread> TakeConnections() {
    std::lock_guard<std::mutex> lock(connections_mutex_);
    return std::move(connections_);
  }

  void Accept() {
    acceptor_->async_accept([this](boost::system::error_code ec, tcp::socket socket) {
      if (!ec) {
        std::lock_guard<std::mutex> lock(connections_mutex_);
        // A finished connection erases its own entry by id; the thread object moves
        // with the lambda and joins itself at the end.
        connections_.emplace_back([s = std::move(socket), responder = responder_,
                                   delay = response_delay_ms_, requests = requests_,
                                   this]() mutable {
          Serve(std::move(s), responder, delay, requests);
          std::thread::id mine = std::this_thread::get_id();
          std::thread self;
          {
            std::lock_guard<std::mutex> lock(connections_mutex_);
            for (auto it = connections_.begin(); it != connections_.end(); ++it) {
              if (it->get_id() == mine) {
                self = std::move(*it);
                connections_.erase(it);
                break;
              }
            }
          }
          if (self.joinable()) self.detach();
        });
      }
      if (!stop_requested_) Accept();
    });
  }

  std::mutex connections_mutex_;
  std::vector<std::thread> connections_;

  static void Serve(tcp::socket socket, const std::shared_ptr<Responder>& responder,
                    int response_delay_ms, const std::shared_ptr<std::atomic<int>>& requests) {
    try {
      beast::flat_buffer buffer;
      http::request<http::string_body> req;
      http::read(socket, buffer, req);

      requests->fetch_add(1);
      if (response_delay_ms > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(response_delay_ms));
      }

      http::response<http::string_body> res = (*responder)(req);
      http::write(socket, res);

      beast::error_code ec;
      socket.shutdown(tcp::socket::shutdown_send, ec);
    } catch (const std::exception& e) {
      spdlog::debug("FakeHttpServer: {}", e.what());
    }
  }

  std::shared_ptr<Responder> responder_;
  std::shared_ptr<net::io_context> ioc_;
  std::shared_ptr<tcp::acceptor> acceptor_;
  int port_ = 0;
  int response_delay_ms_ = 0;
  std::shared_ptr<std::atomic<int>> requests_;
  std::thread server_thread_;
  std::atomic<bool> stop_requested_{false};
};

class FakeEndpoint : public FakeHttpServer {
 public:
  explicit FakeEndpoint(int response_delay_ms = 0) : FakeHttpServer(Answer, response_delay_ms) {}

  // The answer is built by a static function, so the counts a test wants to observe
  // live where that function can read them.
  static void ReportUsage(int prompt_tokens, int completion_tokens) {
    prompt_tokens_.store(prompt_tokens, std::memory_order_relaxed);
    completion_tokens_.store(completion_tokens, std::memory_order_relaxed);
  }

 private:
  static http::response<http::string_body> Answer(const http::request<http::string_body>& req) {
    http::response<http::string_body> res;
    if (req.target() == "/api/chat" && req.method() == http::verb::post) {
      res.result(http::status::ok);
      res.set(http::field::content_type, "application/json");
      res.body() = R"({"message":{"content":"OK"}}
{"done":true,"prompt_eval_count":)" + std::to_string(prompt_tokens_.load(std::memory_order_relaxed)) +
                   R"(,"eval_count":)" + std::to_string(completion_tokens_.load(std::memory_order_relaxed)) + R"(}
)";
    } else if (req.target() == "/api/tags" && req.method() == http::verb::get) {
      // The catalogue a vendor is asked for by name. Served here so a case can tell whether the
      // page's model list was asked at the address this endpoint owns rather than at the one the
      // vendor's row names.
      res.result(http::status::ok);
      res.set(http::field::content_type, "application/json");
      res.body() = R"({"models":[{"name":"test-model"},{"name":"second-model"}]})";
    } else {
      res.result(http::status::not_found);
    }
    res.prepare_payload();
    return res;
  }

  static inline std::atomic<int> prompt_tokens_{1234};
  static inline std::atomic<int> completion_tokens_{56};
};

// The name is a string, and this says so instead of leaving it to a conversion. A brace-init
// list of char* here was read as something other than a string on CI's Boost, so the config
// serialized without the name and startup threw "Missing agent name"; assigning a constructed
// value is what made those tests pass.
inline boost::json::value JsonStr(const std::string& s) {
  return boost::json::value(boost::json::string(s));
}

inline std::string WriteAgentsFile(const fs::path& dir, int endpoint_port,
                                   const std::string& vendor = "ollama",
                                   const std::string& mcp_name = "",
                                   const std::string& mcp_url = "",
                                   int mcp_timeout_ms = 0,
                                   const std::string& approval_pattern = "",
                                   const std::vector<std::string>& tools = {}) {
  std::error_code ec;
  fs::create_directories(dir / ".pu", ec);
  REQUIRE_FALSE(ec);
  fs::path path = dir / ".pu" / "agents.json";

  boost::json::object endpoint;
  endpoint["vendor"] = JsonStr(vendor);
  endpoint["protocol"] = JsonStr(std::string(model::ProtocolName(
      model::DefaultRoute(model::ParseVendorId(vendor).value()).protocol)));
  endpoint["address"] = JsonStr("http://127.0.0.1:" + std::to_string(endpoint_port));
  endpoint["model"] = JsonStr("test-model");

  boost::json::object security;
  // Nothing at all, which is the root under the workspace: the same place `"."` resolves to,
  // written the way a file that names no root writes it. A case that needs a narrower or a
  // wider root sets it, and the report says where the tool will be allowed to write.
  security["sandbox_root"] = JsonStr(".");
  security["forbidden_patterns"] = boost::json::array{};
  // A command matching this needs approval. Empty means the policy names none, which is
  // what every case but the approval one wants.
  if (!approval_pattern.empty()) {
    security["approval_patterns"] = boost::json::array{JsonStr(approval_pattern)};
  }

  boost::json::object agent;
  agent["name"] = JsonStr("chat");
  agent["description"] = JsonStr("Chat agent");
  agent["endpoint"] = std::move(endpoint);
  agent["security"] = std::move(security);

  // An empty list writes no `tools` key at all, which is what "every builtin" looks like in a
  // file: a case that narrows the list has to write one.
  if (!tools.empty()) {
    boost::json::array listed;
    for (const std::string& tool : tools) listed.push_back(JsonStr(tool));
    agent["tools"] = std::move(listed);
  }

  if (!mcp_url.empty()) {
    boost::json::object server;
    server["name"] = JsonStr(mcp_name);
    server["url"] = JsonStr(mcp_url);
    if (mcp_timeout_ms > 0) server["timeout_ms"] = mcp_timeout_ms;
    agent["mcp_servers"] = boost::json::array{std::move(server)};
  }

  const std::string text = boost::json::serialize(agent);
  {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    REQUIRE(file.is_open());
    file << text;
    REQUIRE(file.good());
  }
  return path.string();
}

struct HttpResponse {
  unsigned status = 0;
  std::string body;
};

class TestHttpClient {
 public:
  explicit TestHttpClient(const std::string& address, int port) : host_(address), port_(port) {}

  std::string Get(const std::string& path) { return GetRaw(path).body; }

  HttpResponse GetRaw(const std::string& path) { return Request(http::verb::get, path, ""); }

  std::string Post(const std::string& path, const boost::json::value& body) {
    return PostFull(path, body).body;
  }

  HttpResponse PostFull(const std::string& path, const boost::json::value& body) {
    return Request(http::verb::post, path, boost::json::serialize(body));
  }

  HttpResponse PostRaw(const std::string& path, const std::string& body) {
    return Request(http::verb::post, path, body);
  }

  // An upload states the media type of the bytes and, when the page knows it, the file name.
  // The type is the whole of what `/api/attachment` decides on, so a case that does not choose
  // it is not exercising the route.
  HttpResponse PostFile(const std::string& path, const std::string& body,
                        const std::string& media_type, const std::string& filename = "") {
    return Request(http::verb::post, path, body, media_type, filename);
  }

  HttpResponse Patch(const std::string& path, const boost::json::value& body) {
    return Request(http::verb::patch, path, boost::json::serialize(body));
  }

 private:
  HttpResponse Request(http::verb method, const std::string& path, const std::string& body,
                       const std::string& media_type = "application/json",
                       const std::string& filename = "") {
    try {
      net::io_context ioc;
      tcp::resolver resolver(ioc);
      beast::tcp_stream stream(ioc);

      auto endpoints = resolver.resolve(host_, std::to_string(port_));
      stream.connect(endpoints);

      http::request<http::string_body> req(method, path, 11);
      req.set(http::field::host, host_);
      req.set(http::field::content_type, media_type);
      if (!filename.empty()) {
        req.set(http::field::content_disposition, "filename=\"" + filename + "\"");
      }
      req.set(http::field::content_length, std::to_string(body.size()));
      req.body() = body;
      req.prepare_payload();

      http::write(stream, req);

      beast::flat_buffer buffer;
      http::response<http::string_body> res;
      http::read(stream, buffer, res);

      beast::error_code ec;
      stream.socket().shutdown(tcp::socket::shutdown_both, ec);

      return HttpResponse{res.result_int(), res.body()};
    } catch (const std::exception& e) {
      throw std::runtime_error(std::string("HTTP request failed: ") + e.what());
    }
  }

  std::string host_;
  int port_;
};

class ServeHarness {
 public:
  struct McpServer {
    std::string name;
    std::string url;
    // Zero means "write no timeout_ms at all", so the client falls back to its shipped default.
    // A case that wants the deadline to fire quickly says so instead of waiting for it.
    int timeout_ms = 0;
  };

  struct UnreachableEndpoint {};

  // A port that refuses connections for as long as the object lives. A port sampled and then
  // released can be taken by another case in a parallel run, which turns this failure into a
  // successful turn and the test into a false pass.
  class ReservedDeadPort {
   public:
    ReservedDeadPort() {
#ifdef _WIN32
      if (!WinsockSession::Ready()) return;
      socket_ = socket(AF_INET, SOCK_STREAM, 0);
      if (socket_ == INVALID_SOCKET) return;
      sockaddr_in addr{};
      addr.sin_family = AF_INET;
      addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      addr.sin_port = 0;
      if (bind(socket_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        closesocket(socket_);
        socket_ = INVALID_SOCKET;
        return;
      }
      int size = sizeof(addr);
      if (getsockname(socket_, reinterpret_cast<sockaddr*>(&addr), &size) == SOCKET_ERROR) return;
      port_ = ntohs(addr.sin_port);
#endif
    }
    ~ReservedDeadPort() {
#ifdef _WIN32
      if (socket_ != INVALID_SOCKET) closesocket(socket_);
#endif
    }
    ReservedDeadPort(const ReservedDeadPort&) = delete;
    ReservedDeadPort& operator=(const ReservedDeadPort&) = delete;

    int Port() const { return port_; }

   private:
#ifdef _WIN32
    SOCKET socket_ = INVALID_SOCKET;
#endif
    int port_ = 0;
  };

  // A harness whose endpoint is not listening, which is the failure the crash investigation
  // reproduced: the turn fails where the transport does, not where a handler returns an error.
  ServeHarness(UnreachableEndpoint, const std::string& vendor = "ollama") {
    static std::atomic<int> seq{0};
    std::string tag = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                      "_" + std::to_string(seq.fetch_add(1));
    home_ = UniqueTempPath("pu_serve_" + tag);
    fs::create_directories(home_ / ".pu");

    data_home_ = UniqueTempPath("pu_test_data");
    env_ = std::make_unique<ScopedEnvironment>(ScopedEnvironment::Entries{
        {"HOME", home_.string()},
        {"PU_HOME", data_home_.string()},
    });

    dead_port_ = std::make_unique<ReservedDeadPort>();
    WriteAgentsFile(home_, dead_port_->Port(), vendor, "", "");

    {
      ScopedWorkingDir in_home(home_);
      runtime_ = std::make_unique<pu::Runtime>();
      runtime_->Initialize();
    }

    port_ = FindFreePort();
    server_thread_ =
        std::thread([this] { cli::RunServe(kServeHost, static_cast<std::uint16_t>(port_), *runtime_); });
    if (WaitForPort(kServeHost, port_, 15000)) return;
    Stop();
    FAIL("the server never took the port FindFreePort named");
  }

  // `tools` is the agent's own list, written into the workspace's `agents.json`: a case that
  // cares which builtins an agent has says so here rather than editing the file afterwards.
  explicit ServeHarness(const std::string& vendor = "ollama", int endpoint_delay_ms = 0,
                        std::optional<McpServer> mcp = std::nullopt,
                        std::vector<std::string> tools = {}) {
    static std::atomic<int> seq{0};
    std::string tag = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                      "_" + std::to_string(seq.fetch_add(1));
    home_ = UniqueTempPath("pu_serve_" + tag);
    fs::create_directories(home_ / ".pu");

    // A workspace of its own, and the environment pointing at it. Both are restored by the
    // scoped owners, which run even when a REQUIRE below throws: a constructor that died
    // halfway used to leave PU_HOME naming a directory this harness had already removed, and
    // whichever case ran next failed on it.
    //
    // The data directory is a member and not a temporary: it names a directory this harness
    // creates files in, so the destructor has to be able to remove it. Held only inside the
    // entries below, it outlived every place that could have cleaned it up.
    data_home_ = UniqueTempPath("pu_test_data");
    fs::create_directories(data_home_);
    env_ = std::make_unique<ScopedEnvironment>(ScopedEnvironment::Entries{
        {"HOME", home_.string()},
        {"PU_HOME", data_home_.string()},
    });

    endpoint_ = std::make_unique<FakeEndpoint>(endpoint_delay_ms);

    WriteAgentsFile(home_, endpoint_->Port(), vendor, mcp ? mcp->name : "",
                    mcp ? mcp->url : "", mcp ? mcp->timeout_ms : 0, "", tools);
    {
      // Read back what was written, the way the runtime will. A config the harness cannot
      // round-trip here would surface deeper as an unrelated startup error.
      std::ifstream written(home_ / ".pu" / "agents.json", std::ios::binary);
      REQUIRE(written.is_open());
      const std::string text((std::istreambuf_iterator<char>(written)),
                             std::istreambuf_iterator<char>());
      CAPTURE(text);
      const boost::json::value parsed = boost::json::parse(text);
      const boost::json::value& first = parsed.at("name");
      REQUIRE(first.is_string());
      REQUIRE(boost::json::value_to<std::string>(first) == "chat");
    }

    {
      ScopedWorkingDir in_home(home_);
      runtime_ = std::make_unique<pu::Runtime>();
      runtime_->Initialize();
    }

    // FindFreePort closes the socket it bound, so the port can be taken back before
    // RunServe binds it. On a loss the thread is joined before the REQUIRE fires:
    // an exception out of a constructor skips the destructor, and a detached thread
    // still running RunServe would then abort the whole test binary at exit.
    for (int attempt = 0; attempt < 3; ++attempt) {
      port_ = FindFreePort();
      REQUIRE(port_ > 0);

      server_thread_ =
          std::thread([this] { cli::RunServe(kServeHost, static_cast<std::uint16_t>(port_), *runtime_); });

      if (WaitForPort(kServeHost, port_, 15000)) return;
      Stop();
    }
    FAIL("the server never took the port FindFreePort named");
  }

  ~ServeHarness() {
    Stop();
    std::error_code ec;
    fs::remove_all(home_, ec);
    // The data directory is created by the constructor whether or not a case names it, so the
    // same exit path removes it. Leaving it behind left one entry per case in the temp
    // directory, invisible because nothing removed the directory that contained it.
    fs::remove_all(data_home_, ec);
  }

  void Stop() {
    if (stopped_) return;
    stopped_ = true;
    platform::ShutdownToken()->store(true, std::memory_order_release);
    if (server_thread_.joinable()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      server_thread_.join();
    }
    platform::ShutdownToken()->store(false, std::memory_order_release);
    if (runtime_) runtime_->Shutdown();
  }

  const fs::path& Home() const { return home_; }

  TestHttpClient Client() const { return TestHttpClient(kServeHost, port_); }

  int Port() const { return port_; }

  int EndpointRequests() const { return endpoint_ ? endpoint_->Requests() : 0; }

  Runtime& RuntimeRef() { return *runtime_; }

 private:
  fs::path home_;
  // PU_HOME: a directory of its own, removed by the destructor alongside `home_`.
  fs::path data_home_;
  // Restores HOME and PU_HOME together, in the order they were set, whenever this harness
  // stops being alive — including on the way out of a failed constructor.
  std::unique_ptr<ScopedEnvironment> env_;
  std::unique_ptr<FakeEndpoint> endpoint_;
  // Held so the endpoint port refuses connections for the whole life of this harness.
  std::unique_ptr<ReservedDeadPort> dead_port_;
  int port_ = 0;
  std::unique_ptr<pu::Runtime> runtime_;
  std::thread server_thread_;
  bool stopped_ = false;
};

}  // namespace pu::tests

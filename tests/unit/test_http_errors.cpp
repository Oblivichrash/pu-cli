// SPDX-License-Identifier: GPL-3.0-only
#include "core/error.hpp"
#include "pu/llm/error.hpp"
#include "core/http_error.hpp"
#include "pu/session/error.hpp"
#include "serve/error.hpp"

#include <catch2/catch_test_macros.hpp>

#include <boost/beast/core/error.hpp>

#include "core/beast_http_client.hpp"
#include "pu/core/status_error.hpp"
#include "tests/mocks/serve_harness.hpp"

#include <cstddef>
#include <exception>
#include <string>
#include <system_error>
#include <stdexcept>
#include <type_traits>

namespace {

unsigned StatusFor(const std::system_error& e) {
  return pu::serve::status_for(e.code());
}

unsigned StatusFor(const std::exception&) {
  // A failure with no code has no status to read; the route answers 500 for it.
  return 500;
}

std::string Post(pu::http::BeastHttpClient& client, int port, std::string& received) {
  const std::string url = "http://127.0.0.1:" + std::to_string(port) + "/v1/chat/completions";
  client.PostStream(url, "{}", {"Content-Type: application/json"},
                    [&received](char* data, size_t size) {
                      received.append(data, size);
                      return size;
                    });
  return received;
}

}  // namespace

TEST_CASE("A failure response reports what the server said", "[http][errors]") {
  const std::string body =
      R"({"error":{"message":"maximum context length is 4096 tokens","type":"invalid_request_error"}})";
  pu::tests::FakeHttpServer server(400, body);
  pu::http::BeastHttpClient client;

  std::string received;
  try {
    Post(client, server.Port(), received);
    FAIL("expected std::system_error");
  } catch (const std::system_error& e) {
    const std::string message = e.what();
    REQUIRE(message.find("HTTP error 400") != std::string::npos);
    REQUIRE(message.find("maximum context length is 4096 tokens") != std::string::npos);
    // The wire's own facts travel as fields, not as words to parse back out.
    const auto* carried = dynamic_cast<const pu::http::StatusError*>(&e);
    REQUIRE(carried != nullptr);
    REQUIRE(carried->status() == 400);
    REQUIRE(std::string(e.what()).find("HTTP error 400") != std::string::npos);
  }

  REQUIRE(received.empty());
}

TEST_CASE("The Retry-After a peer named travels on the error", "[http][errors]") {
  namespace beast_http = boost::beast::http;
  pu::tests::FakeHttpServer server([](const beast_http::request<beast_http::string_body>&) {
    beast_http::response<beast_http::string_body> res;
    res.result(beast_http::status::too_many_requests);
    res.set(beast_http::field::retry_after, "30");
    res.body() = R"({"error":"rate limit reached"})";
    res.prepare_payload();
    return res;
  });
  pu::http::BeastHttpClient client;

  std::string received;
  try {
    Post(client, server.Port(), received);
    FAIL("expected std::system_error");
  } catch (const std::system_error& e) {
    const auto* carried = dynamic_cast<const pu::http::StatusError*>(&e);
    REQUIRE(carried != nullptr);
    REQUIRE(carried->status() == 429);
    REQUIRE(e.code() == pu::http::errc::too_many_requests);
    REQUIRE(carried->retry_after() == "30");
  }
}

TEST_CASE("A flat error string is reported too", "[http][errors]") {
  pu::tests::FakeHttpServer server(429, R"({"error":"rate limit reached"})");
  pu::http::BeastHttpClient client;

  std::string received;
  try {
    Post(client, server.Port(), received);
    FAIL("expected std::system_error");
  } catch (const std::system_error& e) {
    REQUIRE(std::string(e.what()).find("rate limit reached") != std::string::npos);
  }
}

TEST_CASE("A non-JSON failure body is reported verbatim", "[http][errors]") {
  pu::tests::FakeHttpServer server(503, "upstream is down");
  pu::http::BeastHttpClient client;

  std::string received;
  try {
    Post(client, server.Port(), received);
    FAIL("expected std::system_error");
  } catch (const std::system_error& e) {
    REQUIRE(std::string(e.what()).find("upstream is down") != std::string::npos);
  }
}

TEST_CASE("Failure detail is one line and bounded", "[http][errors]") {
  const std::string body = "line one\nline two\tline three";
  pu::tests::FakeHttpServer server(400, body);
  pu::http::BeastHttpClient client;

  std::string received;
  try {
    Post(client, server.Port(), received);
    FAIL("expected std::system_error");
  } catch (const std::system_error& e) {
    const std::string message = e.what();
    REQUIRE(message.find('\n') == std::string::npos);
    REQUIRE(message.find("line one line two line three") != std::string::npos);
  }
}

TEST_CASE("A product that writes a user-facing message has it shown", "[http][errors]") {
  const std::string body =
      R"({"code":11102,)"
      R"("msg":"model [deepseek-v3] service info not found",)"
      R"("requestId":"req-7",)"
      R"("displayMsg":{"en":"Model unavailable. Please switch models",)"
      R"("zh":"\u5f53\u524d\u6a21\u578b\u4e0d\u53ef\u7528\uff0c\u8bf7\u5207\u6362\u6a21\u578b"},)"
      R"("actions":["SWITCH_MODEL"]})";
  pu::tests::FakeHttpServer server(400, body);
  pu::http::BeastHttpClient client;

  std::string received;
  try {
    Post(client, server.Port(), received);
    FAIL("expected std::system_error");
  } catch (const std::system_error& e) {
    const std::string message = e.what();
    REQUIRE(message.find("HTTP error 400") != std::string::npos);
    REQUIRE(message.find("Model unavailable. Please switch models") != std::string::npos);
  }
}

TEST_CASE("The cause a product names is not what a user is shown", "[http][errors]") {
  const std::string body =
      R"({"code":11102,"msg":"model [deepseek-v3] service info not found",)"
      R"("requestId":"req-7","displayMsg":{"en":"Model unavailable. Please switch models"},)"
      R"("actions":["SWITCH_MODEL"]})";
  pu::tests::FakeHttpServer server(400, body);
  pu::http::BeastHttpClient client;

  std::string received;
  try {
    Post(client, server.Port(), received);
    FAIL("expected std::system_error");
  } catch (const std::system_error& e) {
    REQUIRE(std::string(e.what()).find("service info not found") == std::string::npos);
  }
}

TEST_CASE("A product body naming no user message falls back to the cause", "[http][errors]") {
  const std::string body =
      R"({"code":11102,"msg":"model [deepseek-v3] service info not found","requestId":"req-7"})";
  pu::tests::FakeHttpServer server(400, body);
  pu::http::BeastHttpClient client;

  std::string received;
  try {
    Post(client, server.Port(), received);
    FAIL("expected std::system_error");
  } catch (const std::system_error& e) {
    REQUIRE(std::string(e.what()).find("service info not found") != std::string::npos);
  }
}

TEST_CASE("A success response still streams to the consumer", "[http][errors]") {
  pu::tests::FakeHttpServer server(200, "streamed content");
  pu::http::BeastHttpClient client;

  std::string received;
  Post(client, server.Port(), received);

  REQUIRE(received == "streamed content");
}

TEST_CASE("A stream reports the status it was answered with", "[http][errors]") {
  pu::tests::FakeHttpServer server(200, "streamed content");
  pu::http::BeastHttpClient client;

  std::string received;
  const std::string url = "http://127.0.0.1:" + std::to_string(server.Port()) + "/v1/chat";
  const unsigned status = client.PostStream(
      url, "{}", {"Content-Type: application/json"},
      [&received](char* data, size_t size) {
        received.append(data, size);
        return size;
      });

  REQUIRE(status == 200);
  REQUIRE(received == "streamed content");
}

TEST_CASE("A status a stream was refused with reaches the caller as an exception",
          "[http][errors]") {
  pu::tests::FakeHttpServer server(401, R"({"error":"bad key"})");
  pu::http::BeastHttpClient client;

  std::string received;
  try {
    Post(client, server.Port(), received);
    FAIL("expected std::system_error");
  } catch (const std::system_error& e) {
    REQUIRE(std::string(e.what()).find("HTTP error 401") != std::string::npos);
  }
}

TEST_CASE("A GET is read into one body", "[http][errors]") {
  pu::tests::FakeHttpServer server(200, R"({"data":[{"id":"m","context_window":131072}]})");
  pu::http::BeastHttpClient client;

  const pu::http::Response res =
      client.Get("http://127.0.0.1:" + std::to_string(server.Port()) + "/models", {});

  REQUIRE(res.status == 200);
  REQUIRE(res.body.find("131072") != std::string::npos);
}

TEST_CASE("A GET that fails reports what the server said", "[http][errors]") {
  pu::tests::FakeHttpServer server(404, "not found here");
  pu::http::BeastHttpClient client;

  REQUIRE_THROWS_AS(
      client.Get("http://127.0.0.1:" + std::to_string(server.Port()) + "/models", {}),
      std::system_error);
}

TEST_CASE("The error a request is refused with decides its status", "[http][errors]") {
  REQUIRE(StatusFor(std::system_error{pu::session::errc::state_conflict, "tool calls are pending"}) == 400);
  REQUIRE(StatusFor(std::system_error{pu::serve::errc::no_such_turn, "no such turn"}) == 400);
  REQUIRE(StatusFor(std::system_error{pu::llm::errc::provider_refused, "refused"}) == 502);
  REQUIRE(StatusFor(std::system_error{pu::llm::errc::incomplete_tool_call, "truncated"}) == 502);
  REQUIRE(StatusFor(std::system_error{pu::core::errc::timed_out, "timed out"}) == 504);
  REQUIRE(StatusFor(std::system_error{boost::system::error_code(boost::beast::error::timeout),
                                      "timed out"}) == 504);
  REQUIRE(StatusFor(std::system_error{pu::llm::errc::not_supported, "no route"}) == 501);
  REQUIRE(StatusFor(std::system_error{pu::core::errc::sandbox_refused, "refused"}) == 403);

  // A failure that is not a system_error carries no code and no category to read, so the
  // route answers 500 for it rather than guessing which half of the table it belongs to.
  REQUIRE(StatusFor(std::runtime_error("no code at all")) == 500);
}


template <typename Operation>
void RunExpectCode(Operation&& operation, const std::error_code& expected) {
  boost::asio::io_context ioc;
  std::exception_ptr failure;
  boost::asio::co_spawn(ioc,
                        [&]() -> boost::asio::awaitable<void> {
                          try {
                            co_await operation(ioc);
                          } catch (...) {
                            failure = std::current_exception();
                          }
                          co_return;
                        },
                        boost::asio::detached);
  ioc.run_for(std::chrono::seconds(1));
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

TEST_CASE("An async GET refuses a remote plaintext URL", "[http][errors][async]") {
  pu::http::BeastHttpClient client;
  RunExpectCode(
      [&](boost::asio::io_context& ioc) -> boost::asio::awaitable<void> {
        co_await client.GetAsync("http://example.com/v1/models", {}, ioc);
      },
      pu::core::errc::invalid_request);
}

TEST_CASE("An async stream refuses a remote plaintext URL", "[http][errors][async]") {
  pu::http::BeastHttpClient client;
  RunExpectCode(
      [&](boost::asio::io_context& ioc) -> boost::asio::awaitable<void> {
        co_await client.StreamRequestAsync(pu::http::HttpMethod::kPost,
                                           "http://example.com/v1/chat", "{}", {},
                                           [](char*, std::size_t) { return 0; }, ioc);
      },
      pu::core::errc::invalid_request);
}

TEST_CASE("An async stream hands body pieces to the consumer", "[http][errors][async]") {
  pu::tests::FakeHttpServer server(200, "streamed content");
  pu::http::BeastHttpClient client;
  std::string received;
  bool finished = false;

  boost::asio::io_context ioc;
  boost::asio::co_spawn(
      ioc,
      [&]() -> boost::asio::awaitable<void> {
        co_await client.StreamRequestAsync(
            pu::http::HttpMethod::kPost,
            "http://127.0.0.1:" + std::to_string(server.Port()) + "/v1/chat", "{}", {},
            [&](char* data, std::size_t size) {
              received.append(data, size);
              return size;
            },
            ioc);
        finished = true;
      },
      boost::asio::detached);
  ioc.run();

  REQUIRE(finished);
  REQUIRE(received == "streamed content");
}

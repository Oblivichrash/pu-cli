// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "tests/mocks/mock_http_client.hpp"
#include "pu/llm/llm_types.hpp"

#include <boost/asio/awaitable.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/json.hpp>
#include <catch2/catch_test_macros.hpp>

#include <exception>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <utility>


namespace pu::tests {

inline std::string ReadFixture(const std::string& name) {
  std::ifstream file(std::string(PU_FIXTURES_DIR) + "/" + name, std::ios::binary);
  REQUIRE(file.is_open());
  std::ostringstream buffer;
  buffer << file.rdbuf();
  return buffer.str();
}

template <typename Provider, typename Config>
class ProviderHarness {
 public:
  explicit ProviderHarness(Config config) {
    auto [mock, captured] = MakeMockHttpClient();
    mock_ = std::move(mock);
    captured_ = captured;
    provider_ = std::make_unique<Provider>(std::move(config), std::move(mock_));
  }

  Provider& operator*() { return *provider_; }
  Provider* operator->() { return provider_.get(); }
  Provider& Underlying() { return *provider_; }

  MockHttpClient& Mock() { return *captured_; }

  static std::vector<ChatMessage> History(std::string user_message = "Hi") {
    ChatMessage message;
    message.id = 1;
    message.timestamp = "now";
    message.role = "user";
    message.SetText(std::move(user_message));
    return {message};
  }

  boost::json::value Body() const { return boost::json::parse(captured_->last_body); }

  ChatResult Send(std::string user_message = "Hi") {
    ChatMessage message;
    message.id = 1;
    message.timestamp = "now";
    message.role = "user";
    message.SetText(std::move(user_message));
    std::vector<ChatMessage> history = {message};
    return provider_->Chat(ChatRequest(history, {}));
  }

  ChatResult SendAsync(const ChatRequest& request,
                       CancellationToken cancel_token = CancellationToken::None()) {
    boost::asio::io_context ioc;
    ChatResult result;
    std::exception_ptr failure;
    boost::asio::co_spawn(
        ioc,
        [&]() -> boost::asio::awaitable<void> {
          try {
            result = co_await provider_->ChatAsync(request, ioc, cancel_token);
          } catch (...) {
            failure = std::current_exception();
          }
        },
        boost::asio::detached);
    ioc.run();
    if (failure) std::rethrow_exception(failure);
    return result;
  }

  ChatResult SendAsync(std::string user_message = "Hi") {
    ChatMessage message;
    message.id = 1;
    message.timestamp = "now";
    message.role = "user";
    message.SetText(std::move(user_message));
    std::vector<ChatMessage> history = {message};
    return SendAsync(ChatRequest(history, {}));
  }

  boost::json::value ProbeBody(std::string user_message = "Hi") {
    Send(std::move(user_message));
    return Body();
  }

 private:
  std::shared_ptr<MockHttpClient> mock_;
  MockHttpClient* captured_ = nullptr;
  std::unique_ptr<Provider> provider_;
};

}  // namespace pu::tests

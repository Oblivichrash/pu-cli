// SPDX-License-Identifier: GPL-3.0-only
#include <functional>
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "llm/protocols/chat_completions/provider.hpp"
#include "pu/core/provider_error.hpp"
#include "tests/mocks/provider_harness.hpp"

using namespace pu;
using namespace pu::tests;

using Harness = ProviderHarness<ChatCompletionsProvider, ChatCompletionsProvider::Config>;

TEST_CASE("a stream with no valid data frames is refused", "[openai][stream]") {
  auto config = ChatCompletionsProvider::Config{};
  config.model = "gpt-4o-mini";
  config.api_key = "test-key";
  config.protocol = products::Protocol::kChatCompletions;
  config.address = "https://api.openai.com/v1";
  Harness harness(std::move(config));

  harness.Mock().simulate_response = [](const std::string&, const std::string&,
                                        const std::vector<std::string>&,
                                        std::function<size_t(char*, size_t)> write) {
    static std::string noise = "data: not-json\n\n";
    write(noise.data(), noise.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};

  REQUIRE_THROWS_AS(harness->Chat(ChatRequest(history, {})), std::system_error);
  try {
    harness->Chat(ChatRequest(history, {}));
  } catch (const std::system_error& e) {
    REQUIRE(e.code() == core::provider_errc::bad_response);
  }
}


TEST_CASE("an async stream reports a data frame as it arrives", "[openai][stream][async]") {
  auto config = ChatCompletionsProvider::Config{};
  config.model = "gpt-4o-mini";
  config.api_key = "test-key";
  config.protocol = products::Protocol::kChatCompletions;
  config.address = "https://api.openai.com/v1";
  Harness harness(std::move(config));

  std::vector<std::string> delivered;
  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&,
                                         std::function<size_t(char*, size_t)> write) {
    std::string first = R"(data: {"choices":[{"delta":{"content":"first"}}]})" "\n\n";
    write(first.data(), first.size());
    REQUIRE(delivered == std::vector<std::string>{"first"});

    std::string second = R"(data: {"choices":[{"delta":{"content":"second"}}]})" "\n\n";
    write(second.data(), second.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  ChatRequest request(history, {}, [&](const OutputEvent& event) {
    if (event.kind == OutputEvent::Kind::kText && !event.text.empty()) {
      delivered.push_back(event.text);
    }
  });

  const ChatResult result = harness.SendAsync(request);

  REQUIRE(result.Content() == "firstsecond");
  REQUIRE(delivered == std::vector<std::string>{"first", "second"});
}

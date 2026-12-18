// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "llm/protocols/chat_completions/provider.hpp"
#include "pu/llm/error.hpp"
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
                                        pu::http::WriteCallback write) {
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
    REQUIRE(e.code() == llm::errc::bad_response);
  }
}

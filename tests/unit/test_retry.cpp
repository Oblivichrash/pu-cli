// SPDX-License-Identifier: GPL-3.0-only

#include "pu/core/retry.hpp"
#include "llm/upstream_failure.hpp"

#include "core/error.hpp"
#include "core/error.hpp"
#include "pu/llm/error.hpp"
#include "tests/mocks/provider_harness.hpp"
#include "llm/protocols/chat_completions/provider.hpp"

#include <catch2/catch_test_macros.hpp>

#include <boost/beast/core/error.hpp>

#include <cerrno>
#include <chrono>
#include <functional>
#include <string>
#include <system_error>
#include <vector>

using namespace pu;
using namespace pu::core;
using namespace pu::tests;
using namespace std::chrono_literals;

namespace {

RetryPolicy ImmediatePolicy(int attempts = 3) {
  RetryPolicy policy;
  policy.max_attempts = attempts;
  policy.initial_delay = 0ms;
  policy.max_delay = 0ms;
  return policy;
}

using Harness = ProviderHarness<ChatCompletionsProvider, ChatCompletionsProvider::Config>;

Harness ChatHarness() {
  ChatCompletionsProvider::Config config;
  config.model = "gpt-4o-mini";
  config.address = "https://api.openai.com/v1";
  config.api_key = "test-key";
  config.protocol = products::Protocol::kChatCompletions;
  return Harness(std::move(config));
}

}  // namespace

TEST_CASE("The timeout condition is recognized across categories", "[retry]") {
  REQUIRE(IsTimeout(make_error_code(pu::core::errc::timed_out)));
  REQUIRE(IsTimeout(boost::system::error_code(boost::beast::error::timeout)));
  REQUIRE_FALSE(IsTimeout(make_error_code(pu::core::errc::cancelled)));
}

TEST_CASE("DelayBeforeNextAttempt backs off exponentially until the ceiling", "[retry]") {
  RetryPolicy policy;
  policy.initial_delay = 500ms;
  policy.max_delay = 4000ms;

  REQUIRE(DelayBeforeNextAttempt(policy, 0) == 500ms);
  REQUIRE(DelayBeforeNextAttempt(policy, 1) == 1000ms);
  REQUIRE(DelayBeforeNextAttempt(policy, 2) == 2000ms);
  REQUIRE(DelayBeforeNextAttempt(policy, 3) == 4000ms);
  REQUIRE(DelayBeforeNextAttempt(policy, 4) == 4000ms);
  REQUIRE(DelayBeforeNextAttempt(policy, 20) == 4000ms);
}

TEST_CASE("A Retry-After the peer named replaces the backoff", "[retry]") {
  REQUIRE(AskedRetryDelay("0") == 0ms);
  REQUIRE(AskedRetryDelay("30") == 30s);
  REQUIRE(AskedRetryDelay("not a wait") == std::nullopt);
  REQUIRE(AskedRetryDelay({}) == std::nullopt);
}

TEST_CASE("A parsed upstream wait is read inside the llm layer", "[retry]") {
  REQUIRE(pu::llm::ParseUpstreamFailure(R"({"code":6002,"retry_after":3})").retry_after == 3s);
}

TEST_CASE("an async retry policy repeats a transient failure before any stream output", "[retry]") {
  int calls = 0;
  RetryPolicy policy = ImmediatePolicy(3);

  Harness harness = ChatHarness();
  harness.Underlying().SetRetryPolicy(policy);
  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&,
                                         std::function<size_t(char*, size_t)> cb) {
    ++calls;
    if (calls == 1) {
      throw std::system_error{llm::errc::provider_unavailable, "early failure"};
    }
    std::string chunk = R"(data: {"choices":[{"delta":{"content":"answer"}}]})"
                              "\n\n";
    cb(chunk.data(), chunk.size());
  };

  const ChatResult result = harness.SendAsync();

  REQUIRE(calls == 2);
  REQUIRE(result.Content() == "answer");
}

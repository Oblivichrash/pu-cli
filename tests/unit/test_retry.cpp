// SPDX-License-Identifier: GPL-3.0-only

#include "pu/core/retry.hpp"

#include "pu/config/error.hpp"
#include "pu/core/error.hpp"
#include "pu/llm/error.hpp"
#include "tests/mocks/provider_harness.hpp"
#include "llm/protocols/chat_completions/provider.hpp"

#include <catch2/catch_test_macros.hpp>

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

TEST_CASE("The retry set names the failures worth repeating", "[retry]") {
  REQUIRE(IsRetryable(make_error_code(core::errc::timed_out)));
  REQUIRE(IsRetryable(std::error_code(ECONNREFUSED, std::generic_category())));
  REQUIRE(IsRetryable(make_error_code(llm::errc::provider_unavailable)));
  REQUIRE(IsRetryable(make_error_code(llm::errc::rate_limited)));

  REQUIRE_FALSE(IsRetryable(make_error_code(llm::errc::provider_refused)));
  REQUIRE_FALSE(IsRetryable(make_error_code(pu::config::errc::invalid_config)));
  REQUIRE_FALSE(IsRetryable(make_error_code(core::errc::cancelled)));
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
  REQUIRE(RetryDelayFromContext(HttpRetryContext{.retry_after = "0", .body = {}, .business_code = {}}) == 0ms);
  REQUIRE(RetryDelayFromContext(HttpRetryContext{.retry_after = "30", .body = {}, .business_code = {}}) == 30s);
  REQUIRE(RetryDelayFromContext(HttpRetryContext{.retry_after = "not a wait", .body = {}, .business_code = {}}) ==
          std::nullopt);
}

TEST_CASE("A parsed upstream wait replaces the backoff when no header names one", "[retry]") {
  REQUIRE(RetryDelayFromContext(HttpRetryContext{
              .retry_after = {},
              .body = R"({"code":6002,"retry_after":3})",
              .business_code = "6002",
          }) == 3s);
}

TEST_CASE("A context without a named wait leaves the backoff standing", "[retry]") {
  REQUIRE(RetryDelayFromContext(HttpRetryContext{}) == std::nullopt);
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

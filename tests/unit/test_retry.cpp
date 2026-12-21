// SPDX-License-Identifier: GPL-3.0-only

#include <functional>
#include "pu/core/retry.hpp"
#include "tests/mocks/provider_harness.hpp"
#include "llm/protocols/chat_completions/provider.hpp"
#include "pu/core/status_error.hpp"

#include "pu/core/status_error.hpp"

#include "pu/core/error.hpp"
#include "pu/config/error.hpp"
#include "pu/llm/error.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cerrno>
#include <chrono>
#include <optional>
#include <string>
#include <system_error>
#include <stdexcept>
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

RetryPolicy BackedPolicy(int attempts = 3) {
  RetryPolicy policy;
  policy.max_attempts = attempts;
  policy.initial_delay = 500ms;
  policy.max_delay = 8000ms;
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

TEST_CASE("The retry set says which failures are worth repeating", "[retry]") {
  REQUIRE(make_error_code(core::errc::timed_out) == core::errc::timed_out);
  REQUIRE(make_error_code(llm::errc::rate_limited) == llm::errc::rate_limited);

  // The retry set lives in WithRetry; these hold the identity invariants it relies on:
  // a code is its own enumerator, and no two categories ever compare equal.
  REQUIRE(make_error_code(llm::errc::provider_unavailable) == llm::errc::provider_unavailable);
  REQUIRE_FALSE(make_error_code(core::errc::timed_out) == llm::errc::rate_limited);
  REQUIRE_FALSE(make_error_code(llm::errc::provider_refused) == llm::errc::rate_limited);
  REQUIRE_FALSE(make_error_code(pu::config::errc::invalid_config) == llm::errc::rate_limited);
  REQUIRE_FALSE(make_error_code(pu::core::errc::cancelled) == core::errc::timed_out);
}

TEST_CASE("A wire failure keeps its own code and is still worth repeating", "[retry]") {
  int attempts = 0;
  WithRetry(
      ImmediatePolicy(), [](int, const std::string&, std::chrono::milliseconds) {},
      [&attempts] {
        ++attempts;
        if (attempts == 1) {
          throw std::system_error{std::error_code(ECONNREFUSED, std::generic_category()),
                                  "connect"};
        }
      });
  REQUIRE(attempts == 2);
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

TEST_CASE("WithRetry repeats a transient failure and returns once it succeeds", "[retry]") {
  int attempts = 0;
  std::vector<int> noticed;

  WithRetry(
      ImmediatePolicy(), [&](int attempt, const std::string&, std::chrono::milliseconds) {
        noticed.push_back(attempt);
      },
      [&] {
        ++attempts;
        if (attempts < 3) {
          throw std::system_error{llm::errc::provider_unavailable, "service unavailable"};
        }
      });

  REQUIRE(attempts == 3);
  REQUIRE(noticed == std::vector<int>{1, 2});
}

TEST_CASE("WithRetry rethrows a failure that is not transient", "[retry]") {
  int attempts = 0;

  REQUIRE_THROWS_AS(
      WithRetry(ImmediatePolicy(), nullptr,
                [&] {
                  ++attempts;
                  throw std::system_error{llm::errc::provider_refused, "bad request"};
                }),
      std::system_error);
  REQUIRE(attempts == 1);
}

TEST_CASE("WithRetry raises the last failure once its attempts run out", "[retry]") {
  int attempts = 0;

  try {
    WithRetry(ImmediatePolicy(3), nullptr,
              [&] {
                ++attempts;
                throw std::system_error{llm::errc::provider_unavailable, "still unavailable"};
              });
    FAIL("expected the failure to be raised");
  } catch (const std::system_error& e) {
    REQUIRE(e.code() == llm::errc::provider_unavailable);
  }
  REQUIRE(attempts == 3);
}

TEST_CASE("WithRetry gives a timed-out request one fresh attempt", "[retry]") {
  RetryPolicy policy = ImmediatePolicy(3);
  int attempts = 0;

  REQUIRE_THROWS_AS(
      WithRetry(policy, nullptr,
                [&] {
                  ++attempts;
                  throw std::system_error{core::errc::timed_out, "still waiting"};
                }),
      std::system_error);
  REQUIRE(attempts == 2);
}

TEST_CASE("WithRetry passes a failure it does not own straight through", "[retry]") {
  // Not a system_error, so it is not this loop's to weigh; it leaves as it arrived.
  REQUIRE_THROWS_AS(
      WithRetry(ImmediatePolicy(), nullptr, [] { throw std::runtime_error("nope"); }),
      std::runtime_error);
}

TEST_CASE("WithRetry returns normally when the first attempt does", "[retry]") {
  int attempts = 0;
  WithRetry(
      ImmediatePolicy(), [&](int, const std::string&, std::chrono::milliseconds) { FAIL("retried"); },
      [&] { ++attempts; });
  REQUIRE(attempts == 1);
}

TEST_CASE("WithRetry stops when its guard refuses another attempt", "[retry]") {
  int attempts = 0;
  std::vector<int> noticed;

  try {
    WithRetry(
        ImmediatePolicy(), [&](int attempt, const std::string&, std::chrono::milliseconds) {
          noticed.push_back(attempt);
        },
        [&] {
          ++attempts;
          throw std::system_error{llm::errc::provider_unavailable, "late failure"};
        },
        [&] { return false; });
    FAIL("expected the failure to be raised");
  } catch (const std::system_error& e) {
    REQUIRE(e.code() == llm::errc::provider_unavailable);
    REQUIRE(std::string(e.what()).find("late failure") != std::string::npos);
  }
  REQUIRE(attempts == 1);
  REQUIRE(noticed.empty());
}

TEST_CASE("A Retry-After the peer named replaces the backoff", "[retry]") {
  RetryPolicy policy = BackedPolicy(2);
  std::optional<std::chrono::milliseconds> noticed;
  int attempts = 0;

  // Use the overload with context_fn to enable HTTP-aware retry.
  auto http_context = [](const std::system_error& e) -> pu::core::HttpRetryContext {
    const auto* carried = dynamic_cast<const pu::http::StatusError*>(&e);
    if (!carried) return {};
    return {
      .retry_after = carried->retry_after(),
      .body = carried->body(),
      .business_code = carried->business_code(),
    };
  };

  WithRetry(
      policy,
      [&](int, const std::string&, std::chrono::milliseconds delay) { noticed = delay; },
      [&attempts] {
        ++attempts;
        if (attempts == 1) {
          throw pu::http::StatusError{pu::llm::errc::rate_limited, 429, "slow down", "", "", "0"};
        }
      },
      {}, http_context);

  REQUIRE(attempts == 2);
  // The peer said to go again at once, so the doubling did not happen.
  REQUIRE(noticed.has_value());
  REQUIRE(*noticed == 0ms);
}

TEST_CASE("A header that names no wait leaves the backoff standing", "[retry]") {
  RetryPolicy policy = BackedPolicy(2);
  std::optional<std::chrono::milliseconds> noticed;
  int attempts = 0;

  // Use the overload with context_fn to enable HTTP-aware retry.
  auto http_context = [](const std::system_error& e) -> pu::core::HttpRetryContext {
    const auto* carried = dynamic_cast<const pu::http::StatusError*>(&e);
    if (!carried) return {};
    return {
      .retry_after = carried->retry_after(),
      .body = carried->body(),
      .business_code = carried->business_code(),
    };
  };

  WithRetry(
      policy,
      [&](int, const std::string&, std::chrono::milliseconds delay) { noticed = delay; },
      [&attempts] {
        ++attempts;
        if (attempts == 1) {
          throw pu::http::StatusError{pu::llm::errc::provider_unavailable, 503, "gone", "", "",
                                      "come back later"};
        }
      },
      {}, http_context);

  REQUIRE(attempts == 2);
  REQUIRE(noticed.has_value());
  REQUIRE(*noticed == 500ms);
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

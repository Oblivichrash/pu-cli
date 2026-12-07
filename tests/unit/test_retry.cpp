// SPDX-License-Identifier: GPL-3.0-only

#include "pu/core/retry.hpp"

#include "pu/error/condition.hpp"
#include "pu/error/errc.hpp"
#include "pu/llm/error.hpp"
#include "pu/net/error.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>
#include <system_error>
#include <stdexcept>
#include <vector>

using namespace pu;
using namespace pu::core;
using namespace std::chrono_literals;

namespace {

RetryPolicy ImmediatePolicy(int attempts = 3) {
  RetryPolicy policy;
  policy.max_attempts = attempts;
  policy.initial_delay = 0ms;
  policy.max_delay = 0ms;
  return policy;
}

}  // namespace

TEST_CASE("The conditions say which failures are worth repeating", "[retry]") {
  REQUIRE(make_error_code(net::errc::timed_out) == condition::transient);
  REQUIRE(make_error_code(net::errc::unreachable) == condition::transient);
  REQUIRE(make_error_code(llm::errc::provider_unavailable) == condition::transient);
  REQUIRE(make_error_code(llm::errc::rate_limited) == condition::transient);

  REQUIRE_FALSE(make_error_code(llm::errc::provider_refused) == condition::transient);
  REQUIRE_FALSE(make_error_code(llm::errc::bad_response) == condition::transient);
  REQUIRE_FALSE(make_error_code(net::errc::tls_failed) == condition::transient);
  REQUIRE_FALSE(make_error_code(errc::invalid_config) == condition::transient);
  REQUIRE_FALSE(make_error_code(errc::cancelled) == condition::transient);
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
    REQUIRE(e.code() == condition::transient);
  }
  REQUIRE(attempts == 3);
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

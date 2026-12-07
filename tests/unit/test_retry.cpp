// SPDX-License-Identifier: GPL-3.0-only

#include "pu/core/errors.hpp"
#include "pu/core/retry.hpp"



#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>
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

TEST_CASE("IsTransientStatus names the statuses worth repeating", "[retry]") {
  REQUIRE(IsTransientStatus(429));
  REQUIRE(IsTransientStatus(408));
  REQUIRE(IsTransientStatus(500));
  REQUIRE(IsTransientStatus(502));
  REQUIRE(IsTransientStatus(503));
  REQUIRE(IsTransientStatus(504));

  REQUIRE_FALSE(IsTransientStatus(400));
  REQUIRE_FALSE(IsTransientStatus(401));
  REQUIRE_FALSE(IsTransientStatus(403));
  REQUIRE_FALSE(IsTransientStatus(404));
  REQUIRE_FALSE(IsTransientStatus(200));
  REQUIRE_FALSE(IsTransientStatus(0));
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
        if (attempts < 3) throw HttpError("service unavailable", 503);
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
                  throw HttpError("bad request", 400);
                }),
      HttpError);
  REQUIRE(attempts == 1);
}

TEST_CASE("WithRetry raises the last failure once its attempts run out", "[retry]") {
  int attempts = 0;

  try {
    WithRetry(ImmediatePolicy(3), nullptr,
              [&] {
                ++attempts;
                throw HttpError("still unavailable", 503);
              });
    FAIL("expected the failure to be raised");
  } catch (const HttpError& e) {
    REQUIRE(e.status() == 503);
    REQUIRE(e.IsTransient());
  }
  REQUIRE(attempts == 3);
}

TEST_CASE("WithRetry passes a failure it does not own straight through", "[retry]") {
  REQUIRE_THROWS_AS(
      WithRetry(ImmediatePolicy(), nullptr, [] { throw GenericError("nope"); }), GenericError);
}

TEST_CASE("WithRetry returns normally when the first attempt does", "[retry]") {
  int attempts = 0;
  WithRetry(
      ImmediatePolicy(), [&](int, const std::string&, std::chrono::milliseconds) { FAIL("retried"); },
      [&] { ++attempts; });
  REQUIRE(attempts == 1);
}

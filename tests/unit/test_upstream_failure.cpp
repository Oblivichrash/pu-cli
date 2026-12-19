// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <optional>
#include <string>

#include "pu/core/upstream_failure.hpp"
#include "pu/core/retry.hpp"
#include "pu/core/status_error.hpp"
#include "pu/core/status_error.hpp"
#include "pu/llm/error.hpp"

using namespace std::chrono_literals;

TEST_CASE("an upstream business code is read from nested failure shapes", "[upstream][errors]") {
  const auto nested = pu::llm::ParseUpstreamFailure(
      R"({"code":0,"data":{"error":{"code":6002,"message":"busy","retry_after":3}}})");
  CHECK(nested.code == "6002");
  CHECK(nested.message == "busy");
  REQUIRE(nested.retry_after.has_value());
  CHECK(*nested.retry_after == 3000ms);

  const auto flat = pu::llm::ParseUpstreamFailure(R"({"code":11115,"msg":"too long"})");
  CHECK(flat.code == "11115");
  CHECK(flat.message == "too long");

}

TEST_CASE("an upstream-busy failure asks for another attempt", "[upstream][retry]") {
  pu::core::RetryPolicy policy;
  policy.max_attempts = 2;
  policy.initial_delay = 0ms;
  policy.max_delay = 0ms;
  int attempts = 0;
  std::optional<std::chrono::milliseconds> delay;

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

  pu::core::WithRetry(
      policy, [&](int, const std::string&, std::chrono::milliseconds seen) { delay = seen; },
      [&] {
        ++attempts;
        if (attempts == 1) {
          throw pu::http::StatusError{pu::llm::make_error_code(pu::llm::errc::upstream_busy), 200,
                                      "busy", "", R"({"code":6002,"retry_after":3})", "", "6002"};
        }
      },
      {}, http_context);

  CHECK(attempts == 2);
  REQUIRE(delay.has_value());
  CHECK(*delay == 3000ms);
}

// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <chrono>

#include "pu/core/upstream_failure.hpp"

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

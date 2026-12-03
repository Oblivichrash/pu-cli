// SPDX-License-Identifier: GPL-3.0-only

#include "pu/core/json.hpp"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("A JSON value built from an object stays an object", "[json]") {
  const pu::json::value made =
      pu::json::ObjectValue(pu::json::object{{"covered", 3}});

  REQUIRE(made.is_object());
  REQUIRE_FALSE(made.is_array());
  REQUIRE(boost::json::value_to<int>(made.as_object().at("covered")) == 3);
}

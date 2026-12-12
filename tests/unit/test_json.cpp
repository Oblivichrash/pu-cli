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

TEST_CASE("A null field reads as absent; a field of the wrong shape degrades", "[json]") {
  const pu::json::value parsed =
      pu::json::parse(R"({"content": null, "count": "many", "flags": [1, "x"]})");

  REQUIRE(pu::json::ValueOrDefault<std::string>(parsed, "content", std::string("d")) == "d");
  REQUIRE(pu::json::OptionalOrDefault<int>(parsed, "content") == std::nullopt);
  REQUIRE(pu::json::ValueOrDefault<int>(parsed, "count", 0) == 0);
  REQUIRE(pu::json::ValueOrDefault<int>(parsed, "missing", 7) == 7);
  // A string array skips the items that are not strings rather than failing the read.
  const std::vector<std::string> flags = pu::json::StringArrayOrEmpty(parsed, "flags");
  REQUIRE(flags.size() == 1);
  REQUIRE(flags.front() == "x");
}

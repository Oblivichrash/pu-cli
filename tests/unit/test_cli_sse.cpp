// SPDX-License-Identifier: GPL-3.0-only


#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <string>

#include "pu/app/cli.hpp"
#include "pu/core/json.hpp"
#include "pu/core/sse_parser.hpp"

namespace {

pu::cli::SseOptions Options() {
  pu::cli::SseOptions options;
  options.url = "https://feed.invalid/events";
  return options;
}

pu::core::SseEvent EventWith(std::string event, std::string id, std::string data) {
  pu::core::SseEvent out;
  out.event = std::move(event);
  out.id = std::move(id);
  out.data = std::move(data);
  return out;
}

}  // namespace

TEST_CASE("An event prints its framing above its payload", "[sse][format]") {
  const std::string text =
      pu::tools::FormatSseEvent(EventWith("tick", "42", "{\"v\":1}"), Options());
  REQUIRE(text == "event: tick  id: 42\n{\"v\":1}");
}

TEST_CASE("An event that names nothing prints only its payload", "[sse][format]") {
  const std::string text = pu::tools::FormatSseEvent(EventWith("", "", "hello"), Options());
  REQUIRE(text == "hello");
}

TEST_CASE("A quiet run leaves the payload alone", "[sse][format]") {
  pu::cli::SseOptions options = Options();
  options.quiet = true;
  const std::string text = pu::tools::FormatSseEvent(EventWith("tick", "42", "hello"), options);
  REQUIRE(text == "hello");
}

TEST_CASE("The JSON printing is one object per line, and omits what the server did not name",
          "[sse][format]") {
  pu::cli::SseOptions options = Options();
  options.format = pu::cli::SseFormat::kJson;

  const std::string named =
      pu::tools::FormatSseEvent(EventWith("tick", "42", "{\"v\":1}"), options);
  REQUIRE(named.find('\n') == std::string::npos);

  const boost::json::value parsed = boost::json::parse(named);
  REQUIRE(pu::json::ValueOrDefault<std::string>(parsed, "event", "") == "tick");
  REQUIRE(pu::json::ValueOrDefault<std::string>(parsed, "id", "") == "42");
  REQUIRE(pu::json::ValueOrDefault<std::string>(parsed, "data", "") == "{\"v\":1}");

  const boost::json::value unnamed =
      boost::json::parse(pu::tools::FormatSseEvent(EventWith("", "", "hello"), options));
  REQUIRE_FALSE(unnamed.as_object().contains("event"));
  REQUIRE_FALSE(unnamed.as_object().contains("id"));
  REQUIRE(pu::json::ValueOrDefault<std::string>(unnamed, "data", "") == "hello");
}

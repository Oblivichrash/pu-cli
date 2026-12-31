// SPDX-License-Identifier: GPL-3.0-only

#include "pu/core/error.hpp"
#include "pu/core/provider_error.hpp"
#include "mcp/error.hpp"
#include "pu/session/error.hpp"
#include "serve/error.hpp"

#include <catch2/catch_test_macros.hpp>
#include <cerrno>
#include <string>
#include <system_error>

namespace {

using core_c = pu::core::errc;
using config_c = pu::config::errc;
using provider_c = pu::core::provider_errc;
using mcp_c = pu::mcp::errc;
using session_c = pu::session::errc;
using serve_c = pu::serve::errc;

}  // namespace

TEST_CASE("A code is its own enumerator, and no other", "[errors]") {
  // default_error_condition() is left at its standard-library default, the code's own
  // identity, so == holds between a code and its enumerator and holds between nothing else.
  REQUIRE(pu::core::make_error_code(core_c::timed_out) == core_c::timed_out);
  REQUIRE(pu::core::make_provider_error_code(provider_c::rate_limited) == provider_c::rate_limited);
  REQUIRE(pu::serve::make_error_code(serve_c::no_such_turn) == serve_c::no_such_turn);
  REQUIRE(pu::mcp::make_error_code(mcp_c::not_connected) == mcp_c::not_connected);
  REQUIRE(pu::session::make_error_code(session_c::invalid_value) == session_c::invalid_value);
  REQUIRE(pu::config::make_error_code(config_c::invalid_config) == config_c::invalid_config);
  REQUIRE(pu::core::make_error_code(core_c::cancelled) == core_c::cancelled);
  REQUIRE(pu::core::make_error_code(core_c::invalid_url) == core_c::invalid_url);

  // No failure enumerator is zero: zero is what a default-constructed code carries, and a
  // failure whose value were zero would read as false wherever a code is tested for truth.
  REQUIRE(pu::core::make_error_code(core_c::timed_out).value() != 0);
  REQUIRE(pu::core::make_error_code(core_c::cancelled).value() != 0);
  REQUIRE(pu::core::make_provider_error_code(provider_c::provider_refused).value() != 0);
  REQUIRE(pu::mcp::make_error_code(mcp_c::not_connected).value() != 0);
  REQUIRE(pu::session::make_error_code(session_c::invalid_value).value() != 0);
  REQUIRE(pu::serve::make_error_code(serve_c::invalid_body).value() != 0);
  REQUIRE(pu::config::make_error_code(config_c::invalid_config).value() != 0);
  REQUIRE(pu::core::make_error_code(core_c::timed_out));

  // The categories are distinct, so two modules' codes can never compare equal -- including
  // the same enumerator name raised in two of them.
  REQUIRE(pu::core::make_error_code(core_c::timed_out) != pu::mcp::errc::request_timeout);
  REQUIRE(pu::serve::make_error_code(serve_c::no_such_turn) != pu::session::errc::state_conflict);
}

TEST_CASE("A wire failure crosses as the library raised it", "[errors]") {
  // No door relabels a foreign code: the condition it answers to is the standard one a
  // reader classifies by. The generic category keeps an errno comparison portable to
  // Windows, where system_category does not answer to std::errc for errno values.
  const std::error_code refused = std::error_code(ECONNREFUSED, std::generic_category());
  REQUIRE(refused == std::errc::connection_refused);
  REQUIRE(refused.category() == std::generic_category());

  // The code carries the reason; what() only carries what the throw site said, and
  // libraries differ on whether they append the category's message to it.
  try {
    throw std::system_error{refused, "connect"};
  } catch (const std::system_error& e) {
    REQUIRE(e.code() == std::errc::connection_refused);
    REQUIRE_FALSE(std::string(e.code().message()).empty());
    REQUIRE(std::string(e.what()).find("connect") != std::string::npos);
  }
}

TEST_CASE("Each category carries its own name and words", "[errors]") {
  REQUIRE(pu::core::provider_category().name() == std::string("pu.llm"));
  REQUIRE(pu::serve::category().name() == std::string("pu.serve"));
  REQUIRE(pu::mcp::category().name() == std::string("pu.mcp"));
  REQUIRE(pu::session::category().name() == std::string("pu.session"));
  REQUIRE(pu::config::category().name() == std::string("pu.config"));
  REQUIRE(pu::core::category().name() == std::string("pu.core"));

  // Every enumerator answers with words, and no two enumerators of a category share them.
  const std::error_category& core_cat = pu::core::category();
  std::string seen;
  for (int v = 0; v <= 7; ++v) {
    const std::string text = core_cat.message(v);
    if (text == "an unknown failure") continue;
    REQUIRE(text != seen);
    seen = text;
  }
}

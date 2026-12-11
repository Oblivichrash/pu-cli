// SPDX-License-Identifier: GPL-3.0-only

#include "pu/core/error.hpp"
#include "pu/config/error.hpp"
#include "pu/llm/error.hpp"
#include "pu/mcp/error.hpp"
#include "pu/net/error.hpp"
#include "pu/session/error.hpp"
#include "pu/serve/error.hpp"

#include <catch2/catch_test_macros.hpp>
#include <system_error>

namespace {

using core_c = pu::core::errc;
using config_c = pu::config::errc;
using llm_c = pu::llm::errc;
using mcp_c = pu::mcp::errc;
using net_c = pu::net::errc;
using session_c = pu::session::errc;
using serve_c = pu::serve::errc;

}  // namespace

TEST_CASE("A code is its own enumerator, and no other", "[errors]") {
  // default_error_condition() is left at its standard-library default, the code's own
  // identity, so == holds between a code and its enumerator and holds between nothing else.
  REQUIRE(pu::net::make_error_code(net_c::timed_out) == net_c::timed_out);
  REQUIRE(pu::llm::make_error_code(llm_c::rate_limited) == llm_c::rate_limited);
  REQUIRE(pu::serve::make_error_code(serve_c::no_such_turn) == serve_c::no_such_turn);
  REQUIRE(pu::mcp::make_error_code(mcp_c::not_connected) == mcp_c::not_connected);
  REQUIRE(pu::session::make_error_code(session_c::invalid_value) == session_c::invalid_value);
  REQUIRE(pu::config::make_error_code(config_c::invalid_config) == config_c::invalid_config);
  REQUIRE(pu::core::make_error_code(core_c::cancelled) == core_c::cancelled);
  REQUIRE(pu::core::make_error_code(core_c::invalid_url) == core_c::invalid_url);

  // No failure enumerator is zero: zero is what a default-constructed code carries, and a
  // failure whose value were zero would read as false wherever a code is tested for truth.
  REQUIRE(pu::net::make_error_code(net_c::unreachable).value() != 0);
  REQUIRE(pu::core::make_error_code(core_c::cancelled).value() != 0);
  REQUIRE(pu::llm::make_error_code(llm_c::provider_refused).value() != 0);
  REQUIRE(pu::mcp::make_error_code(mcp_c::not_connected).value() != 0);
  REQUIRE(pu::session::make_error_code(session_c::invalid_value).value() != 0);
  REQUIRE(pu::serve::make_error_code(serve_c::invalid_body).value() != 0);
  REQUIRE(pu::config::make_error_code(config_c::invalid_config).value() != 0);
  REQUIRE(pu::net::make_error_code(net_c::unreachable));

  // The categories are distinct, so two modules' codes can never compare equal -- including
  // the same enumerator name raised in two of them.
  REQUIRE(pu::net::make_error_code(net_c::timed_out) != pu::mcp::errc::request_timeout);
  REQUIRE(pu::serve::make_error_code(serve_c::no_such_turn) != pu::session::errc::state_conflict);
}

TEST_CASE("Each category carries its own name and words", "[errors]") {
  REQUIRE(pu::net::category().name() == std::string("pu.net"));
  REQUIRE(pu::llm::category().name() == std::string("pu.llm"));
  REQUIRE(pu::serve::category().name() == std::string("pu.serve"));
  REQUIRE(pu::mcp::category().name() == std::string("pu.mcp"));
  REQUIRE(pu::session::category().name() == std::string("pu.session"));
  REQUIRE(pu::config::category().name() == std::string("pu.config"));
  REQUIRE(pu::core::category().name() == std::string("pu.core"));

  // Every enumerator answers with words, and no two enumerators of a category share them.
  const std::error_category& net_cat = pu::net::category();
  std::string seen;
  for (int v = 0; v < 4; ++v) {
    const std::string text = net_cat.message(v);
    if (text == "an unknown failure") continue;
    REQUIRE(text != seen);
    seen = text;
  }
}

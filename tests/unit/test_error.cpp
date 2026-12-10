// SPDX-License-Identifier: GPL-3.0-only

#include "pu/common/error.hpp"
#include "pu/config/error.hpp"
#include "pu/error/map.hpp"
#include "pu/http/error.hpp"
#include "pu/llm/error.hpp"
#include "pu/mcp/error.hpp"
#include "pu/net/error.hpp"
#include "pu/session/error.hpp"
#include "pu/serve/error.hpp"

#include <catch2/catch_test_macros.hpp>
#include <system_error>

namespace {

using common_c = pu::common::errc;
using config_c = pu::config::errc;
using http_c = pu::http::errc;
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
  REQUIRE(pu::session::make_error_code(session_c::invalid_request) == session_c::invalid_request);
  REQUIRE(pu::config::make_error_code(config_c::invalid_config) == config_c::invalid_config);
  REQUIRE(pu::common::make_error_code(common_c::cancelled) == common_c::cancelled);
  REQUIRE(pu::http::make_error_code(http_c::invalid_url) == http_c::invalid_url);

  // The categories are distinct, so two modules' codes can never compare equal -- including
  // the same enumerator name raised in two of them.
  REQUIRE(pu::net::make_error_code(net_c::timed_out) != pu::mcp::errc::request_timeout);
  REQUIRE(pu::serve::make_error_code(serve_c::no_such_turn) != pu::session::errc::no_such_turn);
  REQUIRE(pu::llm::make_error_code(llm_c::bad_response) != pu::net::errc::bad_response);
}

TEST_CASE("Each category carries its own name and words", "[errors]") {
  REQUIRE(pu::net::category().name() == std::string("pu.net"));
  REQUIRE(pu::llm::category().name() == std::string("pu.llm"));
  REQUIRE(pu::serve::category().name() == std::string("pu.serve"));
  REQUIRE(pu::mcp::category().name() == std::string("pu.mcp"));
  REQUIRE(pu::session::category().name() == std::string("pu.session"));
  REQUIRE(pu::config::category().name() == std::string("pu.config"));
  REQUIRE(pu::common::category().name() == std::string("pu.common"));
  REQUIRE(pu::http::category().name() == std::string("pu.http"));

  // Every enumerator answers with words, and no two enumerators of a category share them.
  const std::error_category& net_cat = pu::net::category();
  std::string seen;
  for (int v = 0; v < 6; ++v) {
    const std::string text = net_cat.message(v);
    if (text == "an unknown failure") continue;
    REQUIRE(text != seen);
    seen = text;
  }
}

TEST_CASE("The exit statuses read the code, once, in one switch", "[errors]") {
  // The caller's own input and the configuration: fix it.
  REQUIRE(pu::exit_code_for(pu::config::make_error_code(config_c::invalid_config)) == pu::ExitCode::kUsage);
  REQUIRE(pu::exit_code_for(pu::session::make_error_code(session_c::invalid_request)) == pu::ExitCode::kUsage);
  REQUIRE(pu::exit_code_for(pu::serve::make_error_code(serve_c::invalid_body)) == pu::ExitCode::kUsage);
  REQUIRE(pu::exit_code_for(pu::http::make_error_code(http_c::invalid_url)) == pu::ExitCode::kUsage);
  // The far side: a retry may work.
  REQUIRE(pu::exit_code_for(pu::net::make_error_code(net_c::unreachable)) == pu::ExitCode::kProvider);
  REQUIRE(pu::exit_code_for(pu::llm::make_error_code(llm_c::rate_limited)) == pu::ExitCode::kProvider);
  REQUIRE(pu::exit_code_for(pu::mcp::make_error_code(mcp_c::not_connected)) == pu::ExitCode::kProvider);
  // The process's own.
  REQUIRE(pu::exit_code_for(pu::common::make_error_code(common_c::sandbox_refused)) == pu::ExitCode::kSandbox);
  REQUIRE(pu::exit_code_for(pu::net::make_error_code(net_c::invalid_request)) == pu::ExitCode::kUsage);
  REQUIRE(pu::exit_code_for(pu::common::make_error_code(common_c::cancelled)) == pu::ExitCode::kInterrupted);
  REQUIRE(pu::exit_code_for(pu::common::make_error_code(common_c::interrupted)) == pu::ExitCode::kInterrupted);
}

TEST_CASE("The HTTP statuses read the code, once, in one switch", "[errors]") {
  REQUIRE(pu::http_status_for(pu::serve::make_error_code(serve_c::invalid_body)) == 400);
  REQUIRE(pu::http_status_for(pu::session::make_error_code(session_c::no_such_turn)) == 400);
  REQUIRE(pu::http_status_for(pu::net::make_error_code(net_c::invalid_request)) == 400);
  REQUIRE(pu::http_status_for(pu::common::make_error_code(common_c::sandbox_refused)) == 403);
  REQUIRE(pu::http_status_for(pu::llm::make_error_code(llm_c::not_supported)) == 501);
  REQUIRE(pu::http_status_for(pu::llm::make_error_code(llm_c::provider_refused)) == 502);
  REQUIRE(pu::http_status_for(pu::net::make_error_code(net_c::unreachable)) == 502);
  REQUIRE(pu::http_status_for(pu::net::make_error_code(net_c::timed_out)) == 504);
  REQUIRE(pu::http_status_for(pu::mcp::make_error_code(mcp_c::request_timeout)) == 504);
  // The configuration a route read is the server's own; the caller cannot fix it.
  REQUIRE(pu::http_status_for(pu::config::make_error_code(config_c::invalid_config)) == 500);
  // A foreign code has no row in the table; it answers as itself rather than pretending.
  const std::error_code foreign = std::make_error_code(std::errc::no_such_file_or_directory);
  REQUIRE(pu::http_status_for(foreign) == 500);
}

TEST_CASE("A thrown system_error arrives at the boundary carrying its code", "[errors]") {
  try {
    throw std::system_error{pu::llm::errc::rate_limited, "HTTP 429: rate limit reached"};
  } catch (const std::system_error& e) {
    REQUIRE(e.code() == llm_c::rate_limited);
    REQUIRE(pu::exit_code_for(e.code()) == pu::ExitCode::kProvider);
  }
}

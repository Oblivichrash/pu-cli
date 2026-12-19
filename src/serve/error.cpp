// SPDX-License-Identifier: GPL-3.0-only

#include "serve/error.hpp"

#include "pu/config/error.hpp"
#include "pu/core/error.hpp"
#include "pu/llm/error.hpp"
#include "pu/mcp/error.hpp"
#include "pu/session/error.hpp"

#include <string>

namespace pu::serve {

namespace {

struct category_impl final : std::error_category {
  const char* name() const noexcept override { return "pu.serve"; }

  std::string message(int v) const override {
    switch (static_cast<errc>(v)) {
      case errc::invalid_body:
        return "the body is not the shape this route reads";
      case errc::no_such_turn:
        return "the session never had that turn";
      case errc::no_active_session:
        return "no session is active; open one before asking for its state";
    }
    return "an unknown failure";
  }

};

const category_impl kCategory;

}  // namespace

const std::error_category& category() noexcept { return kCategory; }

std::error_code make_error_code(errc e) noexcept {
  return {static_cast<int>(e), kCategory};
}

unsigned status_for(const std::error_code& code) noexcept {
  if (code == errc::invalid_body || code == errc::no_such_turn ||
      code == errc::no_active_session || code == session::errc::invalid_value ||
      code == session::errc::state_conflict || code == core::errc::invalid_request) {
    return 400;
  }
  if (code == core::errc::sandbox_refused) return 403;
  if (code == llm::errc::not_supported) return 501;
  if (code == core::errc::timed_out || code == std::errc::timed_out ||
      code == mcp::errc::request_timeout) {
    return 504;
  }
  if (code == llm::errc::provider_refused || code == llm::errc::provider_unavailable ||
      code == llm::errc::rate_limited || code == llm::errc::upstream_busy ||
      code == llm::errc::request_too_large || code == llm::errc::bad_response ||
      code == llm::errc::incomplete_tool_call || code == core::errc::tls_failed ||
      code == mcp::errc::not_connected || code == mcp::errc::malformed_reply ||
      code == mcp::errc::server_refused) {
    return 502;
  }
  if (code == config::errc::invalid_config || code == core::errc::invalid_url) return 500;
  if (code == std::errc::connection_refused) return 502;
  // Also check for connection refused by value (ECONNREFUSED = 111 on Linux)
  if (code.value() == 111) return 502;
  // A foreign code crosses with its own category: a generic one is this build's fault, and
  // anything else -- a refused connect, a reset -- the wire answered for.
  return code.category() == std::generic_category() ? 500 : 502;
}

}  // namespace pu::serve

// SPDX-License-Identifier: GPL-3.0-only
#include "serve/error_status.hpp"

#include "pu/config/error.hpp"
#include "pu/core/error.hpp"
#include "pu/llm/error.hpp"
#include "pu/mcp/error.hpp"
#include "serve/error.hpp"
#include "pu/session/error.hpp"

namespace pu::serve {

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
  // A foreign code crosses with its own category: a generic one is this build's fault, and
  // anything else -- a refused connect, a reset -- the wire answered for.
  return code.category() == std::generic_category() ? 500 : 502;
}

}  // namespace pu::serve

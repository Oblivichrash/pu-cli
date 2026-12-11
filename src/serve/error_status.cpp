// SPDX-License-Identifier: GPL-3.0-only
#include "pu/serve/error_status.hpp"

#include "pu/common/error.hpp"
#include "pu/config/error.hpp"
#include "pu/http/error.hpp"
#include "pu/llm/error.hpp"
#include "pu/mcp/error.hpp"
#include "pu/net/error.hpp"
#include "pu/serve/error.hpp"
#include "pu/session/error.hpp"

namespace pu::serve {

unsigned status_for(const std::error_code& code) noexcept {
  if (code == errc::invalid_body || code == errc::unknown_protocol ||
      code == errc::unknown_vendor || code == errc::no_such_turn ||
      code == errc::no_active_session ||
      code == session::errc::invalid_value || code == session::errc::state_conflict ||
      code == net::errc::invalid_request) {
    return 400;
  }
  if (code == common::errc::sandbox_refused) return 403;
  if (code == llm::errc::not_supported) return 501;
  if (code == net::errc::timed_out || code == mcp::errc::request_timeout) return 504;
  if (code == llm::errc::provider_refused || code == llm::errc::provider_unavailable ||
      code == llm::errc::rate_limited || code == llm::errc::bad_response ||
      code == llm::errc::incomplete_tool_call ||
      code == net::errc::unreachable || code == net::errc::refused ||
      code == net::errc::bad_response || code == net::errc::tls_failed ||
      code == mcp::errc::not_connected || code == mcp::errc::malformed_reply) {
    return 502;
  }
  if (code == config::errc::invalid_config || code == http::errc::invalid_url) return 500;
  return code.category() == std::generic_category() ? 500 : 502;
}

}  // namespace pu::serve

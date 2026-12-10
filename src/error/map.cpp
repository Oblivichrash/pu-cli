// SPDX-License-Identifier: GPL-3.0-only
#include "pu/error/map.hpp"

#include "pu/common/error.hpp"
#include "pu/config/error.hpp"
#include "pu/http/error.hpp"
#include "pu/llm/error.hpp"
#include "pu/mcp/error.hpp"
#include "pu/net/error.hpp"
#include "pu/session/error.hpp"
#include "pu/serve/error.hpp"

namespace pu {

ExitCode exit_code_for(const std::error_code& code) noexcept {
  // The caller's own input and the configuration: fix it, a retry cannot help.
  if (code == config::errc::invalid_config ||
      code == llm::errc::not_supported ||
      code == session::errc::invalid_value || code == session::errc::state_conflict ||
      code == serve::errc::invalid_body || code == serve::errc::unknown_protocol ||
      code == serve::errc::unknown_vendor || code == serve::errc::no_such_turn ||
      code == serve::errc::no_active_session ||
      code == net::errc::invalid_request || code == http::errc::invalid_url) {
    return ExitCode::kUsage;
  }
  // The far side: a retry may work.
  if (code == net::errc::unreachable || code == net::errc::timed_out ||
      code == net::errc::refused || code == net::errc::bad_response ||
      code == llm::errc::provider_refused || code == llm::errc::provider_unavailable ||
      code == llm::errc::rate_limited || code == llm::errc::bad_response ||
      code == llm::errc::incomplete_tool_call ||
      code == mcp::errc::not_connected || code == mcp::errc::request_timeout ||
      code == mcp::errc::malformed_reply) {
    return ExitCode::kProvider;
  }
  if (code == common::errc::sandbox_refused) return ExitCode::kSandbox;
  if (code == common::errc::cancelled || code == common::errc::interrupted) {
    return ExitCode::kInterrupted;
  }
  // A failure this build cannot name is not the caller's to fix, and not the provider's:
  // it is a defect, and the usage exit is the least misleading of the five.
  return ExitCode::kUsage;
}

}  // namespace pu

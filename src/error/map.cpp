// SPDX-License-Identifier: GPL-3.0-only
#include "pu/error/map.hpp"

#include "pu/http/error.hpp"
#include "pu/common/error.hpp"
#include "pu/config/error.hpp"
#include "pu/llm/error.hpp"
#include "pu/mcp/error.hpp"
#include "pu/net/error.hpp"
#include "pu/session/error.hpp"
#include "pu/serve/error.hpp"

namespace pu {

namespace {

// A code from a category this build does not carry is one nobody raised on purpose -- a
// library failure a call site forgot to translate. Reading it as a caller fault would
// report "fix your command" for a socket that closed, and reading it as a provider fault
// would suggest a retry for a defect. It is its own answer.
unsigned StatusForUnknown(const std::error_code& code) {
  return code.category() == std::generic_category() ? 500 : 502;
}

}  // namespace

ExitCode exit_code_for(const std::error_code& code) noexcept {
  // The caller's own input and the configuration: fix it, a retry cannot help.
  if (code == config::errc::invalid_config ||
      code == config::errc::invalid_request || code == config::errc::not_found ||
      code == llm::errc::not_supported ||
      code == session::errc::invalid_request || code == session::errc::no_such_turn ||
      code == serve::errc::invalid_body || code == serve::errc::unknown_protocol ||
      code == serve::errc::unknown_vendor || code == serve::errc::no_such_turn ||
      code == net::errc::invalid_request || code == http::errc::invalid_url) {
    return ExitCode::kUsage;
  }
  // The far side: a retry may work.
  if (code == net::errc::unreachable || code == net::errc::timed_out ||
      code == net::errc::refused || code == net::errc::bad_response ||
      code == llm::errc::provider_refused || code == llm::errc::provider_unavailable ||
      code == llm::errc::rate_limited || code == llm::errc::bad_response ||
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

unsigned http_status_for(const std::error_code& code) noexcept {
  if (code == llm::errc::not_supported) return 501;
  // The route's own refusals are the caller's to fix.
  if (code == serve::errc::invalid_body || code == serve::errc::unknown_protocol ||
      code == serve::errc::unknown_vendor || code == serve::errc::no_such_turn ||
      code == session::errc::invalid_request || code == session::errc::no_such_turn ||
      code == net::errc::invalid_request) {
    return 400;
  }
  if (code == common::errc::sandbox_refused) return 403;
  if (code == net::errc::timed_out || code == mcp::errc::request_timeout) return 504;
  if (code == llm::errc::provider_refused || code == llm::errc::provider_unavailable ||
      code == llm::errc::rate_limited || code == llm::errc::bad_response ||
      code == net::errc::unreachable || code == net::errc::refused ||
      code == net::errc::bad_response || code == net::errc::tls_failed ||
      code == mcp::errc::not_connected || code == mcp::errc::malformed_reply) {
    return 502;
  }
  if (code == config::errc::invalid_config ||
      code == config::errc::invalid_request || code == config::errc::not_found ||
      code == http::errc::invalid_url) {
    // The configuration a route read is the server's own; the caller cannot fix it.
    return 500;
  }
  return StatusForUnknown(code);
}

}  // namespace pu

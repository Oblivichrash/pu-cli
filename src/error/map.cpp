// SPDX-License-Identifier: GPL-3.0-only
#include "pu/error/map.hpp"

#include "pu/error/condition.hpp"
#include "pu/error/errc.hpp"
#include "pu/error/classify.hpp"
#include "pu/error/ranges.hpp"
#include "pu/llm/error.hpp"
#include "pu/net/error.hpp"

namespace pu {

ExitCode exit_code_for(const std::error_code& code) noexcept {
  // A code from another category is still a code someone raised on purpose. Reading it as a
  // caller fault rather than mapping it would report "fix your command" for a socket that
  // closed, so the boundary reduces it first and asks again.
  const std::error_code own = classify(code);
  if (own == condition::sandbox_refused) return ExitCode::kSandbox;
  if (own == condition::stopped) return ExitCode::kInterrupted;
  if (own == condition::provider_fault) return ExitCode::kProvider;
  return ExitCode::kUsage;
}

unsigned http_status_for(const std::error_code& code) noexcept {
  const std::error_code own = classify(code);
  if (own == errc::not_supported) return 501;
  if (own == condition::sandbox_refused) return 403;
  if (own == net::errc::timed_out) return 504;
  if (own == condition::stopped) return 499;
  if (own == condition::caller_fault) return 400;
  if (own == condition::provider_fault) return 502;
  return 500;
}

}  // namespace pu

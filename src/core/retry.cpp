// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/retry.hpp"

#include "pu/core/error.hpp"
#include "pu/core/upstream_failure.hpp"
#include "pu/llm/error.hpp"

#include <algorithm>
#include <optional>
#include <string>

namespace pu::core {

namespace {

std::optional<std::chrono::milliseconds> AskedDelay(const std::string& retry_after) {
  if (retry_after.empty()) return std::nullopt;
  const std::size_t first = retry_after.find_first_not_of(" \t");
  if (first == std::string::npos || retry_after[first] < '0' || retry_after[first] > '9') {
    return std::nullopt;
  }
  const std::size_t digits_end = retry_after.find_first_not_of("0123456789", first);
  const std::string digits = digits_end == std::string::npos
                                 ? retry_after.substr(first)
                                 : retry_after.substr(first, digits_end - first);
  if (digits_end != std::string::npos &&
      retry_after.find_first_not_of(" \t", digits_end) != std::string::npos) {
    return std::nullopt;
  }
  long long seconds = 0;
  try {
    seconds = std::stoll(digits);
  } catch (const std::exception&) {
    return std::nullopt;
  }
  constexpr long long kCeiling = 24 * 60 * 60;
  if (seconds > kCeiling) return std::nullopt;
  return std::chrono::milliseconds{seconds * 1000};
}

}  // namespace

std::chrono::milliseconds DelayBeforeNextAttempt(const RetryPolicy& policy, int attempt) {
  const int doublings = std::max(0, attempt);
  const long long cap = static_cast<long long>(policy.max_delay.count());
  long long delay = static_cast<long long>(policy.initial_delay.count());
  for (int i = 0; i < doublings && delay < cap; ++i) delay *= 2;
  return std::chrono::milliseconds{std::min(delay, cap)};
}

bool IsRetryable(const std::error_code& code) noexcept {
  return code == errc::timed_out || code == std::errc::timed_out ||
         code == std::errc::connection_refused || code == std::errc::connection_reset ||
         code == std::errc::connection_aborted || code == std::errc::host_unreachable ||
         code == std::errc::network_unreachable || code == std::errc::broken_pipe ||
         code == std::errc::not_connected || code == llm::errc::provider_unavailable ||
         code == llm::errc::rate_limited;
}

std::optional<std::chrono::milliseconds> RetryDelayFromContext(const HttpRetryContext& context) {
  if (auto asked = AskedDelay(context.retry_after)) return asked;
  if (!context.body.empty()) return pu::llm::ParseUpstreamFailure(context.body).retry_after;
  return std::nullopt;
}

}  // namespace pu::core

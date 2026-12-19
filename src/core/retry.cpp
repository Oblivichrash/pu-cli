// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/retry.hpp"

#include "pu/core/error.hpp"
#include "pu/core/status_error.hpp"
#include "pu/core/upstream_failure.hpp"
#include "pu/llm/error.hpp"
#include <system_error>

#include <algorithm>
#include <optional>
#include <string>
#include <thread>

namespace pu::core {

std::chrono::milliseconds DelayBeforeNextAttempt(const RetryPolicy& policy, int attempt) {
  const int doublings = std::max(0, attempt);
  const long long cap = static_cast<long long>(policy.max_delay.count());
  long long delay = static_cast<long long>(policy.initial_delay.count());
  for (int i = 0; i < doublings && delay < cap; ++i) {
    delay *= 2;
  }
  return std::chrono::milliseconds{std::min(delay, cap)};
}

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

// Extract HTTP context from a system_error using dynamic_cast.
// Used by the base WithRetry for backward compatibility.
HttpRetryContext ExtractHttpContext(const std::system_error& e) {
  const auto* carried = dynamic_cast<const http::StatusError*>(&e);
  if (!carried) return {};
  return {
    .retry_after = carried->retry_after(),
    .body = carried->body(),
    .business_code = carried->business_code(),
  };
}

// Compute retry delay from HTTP context provided by caller.
// Returns delay if this is an upstream_busy error with retry info, else nullopt.
std::optional<std::chrono::milliseconds> BusinessRetryAfter(
    const std::system_error& e, const HttpRetryContext& ctx) {
  if (e.code() != pu::llm::make_error_code(pu::llm::errc::upstream_busy)) return std::nullopt;

  // 1. Retry-After header (highest priority)
  if (!ctx.retry_after.empty()) {
    if (auto asked = AskedDelay(ctx.retry_after); asked.has_value()) return asked;
  }

  // 2. retry_after in response body (fallback for providers that put it there)
  if (!ctx.body.empty()) {
    if (const auto parsed = pu::llm::ParseUpstreamFailure(ctx.body); parsed.retry_after.has_value()) {
      return *parsed.retry_after;
    }
  }

  // 3. Default backoff
  return std::chrono::milliseconds{500};
}

bool WorthRepeating(const std::error_code& code) noexcept {
  return code == errc::timed_out || code == std::errc::timed_out ||
         code == std::errc::connection_refused || code == std::errc::connection_reset ||
         code == std::errc::connection_aborted || code == std::errc::host_unreachable ||
         code == std::errc::network_unreachable || code == std::errc::broken_pipe ||
         code == std::errc::not_connected ||
         code == llm::errc::provider_unavailable || code == llm::errc::rate_limited;
}

}  // namespace

void WithRetry(const RetryPolicy& policy, const RetryNotice& on_retry,
               const std::function<void()>& attempt,
               const std::function<bool()>& may_retry) {
  const int attempts = std::max(1, policy.max_attempts);
  for (int i = 0;; ++i) {
    try {
      attempt();
      return;
    } catch (const std::system_error& e) {
      const HttpRetryContext ctx = ExtractHttpContext(e);
      if (auto business_delay = BusinessRetryAfter(e, ctx); business_delay.has_value()) {
        if (i + 1 < attempts && (!may_retry || may_retry())) {
          if (on_retry) on_retry(i, e.what(), *business_delay);
          std::this_thread::sleep_for(*business_delay);
          continue;
        }
        throw;
      }
      if (!WorthRepeating(e.code()) || (may_retry && !may_retry())) throw;
      const bool timed_out =
          e.code() == errc::timed_out || e.code() == std::errc::timed_out;
      const int allowed_attempts =
          timed_out ? std::min(attempts, std::max(1, policy.max_timeout_attempts)) : attempts;
      if (i + 1 >= allowed_attempts) throw;
      const std::chrono::milliseconds delay =
          AskedDelay(pu::http::RetryAfterOf(e)).value_or(DelayBeforeNextAttempt(policy, i));
      if (on_retry) on_retry(i + 1, e.what(), delay);
      std::this_thread::sleep_for(delay);
    }
  }
}

// Overload with context extractor for HTTP-aware retry decisions.
// context_fn receives the caught system_error and returns HTTP context.
void WithRetry(const RetryPolicy& policy, const RetryNotice& on_retry,
               const std::function<void()>& attempt,
               const std::function<bool()>& may_retry,
               const std::function<HttpRetryContext(const std::system_error&)>& context_fn) {
  const int attempts = std::max(1, policy.max_attempts);
  for (int i = 0;; ++i) {
    try {
      attempt();
      return;
    } catch (const std::system_error& e) {
      const HttpRetryContext ctx = context_fn(e);
      if (auto business_delay = BusinessRetryAfter(e, ctx); business_delay.has_value()) {
        if (i + 1 < attempts && (!may_retry || may_retry())) {
          if (on_retry) on_retry(i, e.what(), *business_delay);
          std::this_thread::sleep_for(*business_delay);
          continue;
        }
        throw;
      }
      if (!WorthRepeating(e.code()) || (may_retry && !may_retry())) throw;
      const bool timed_out =
          e.code() == errc::timed_out || e.code() == std::errc::timed_out;
      const int allowed_attempts =
          timed_out ? std::min(attempts, std::max(1, policy.max_timeout_attempts)) : attempts;
      if (i + 1 >= allowed_attempts) throw;
      const std::chrono::milliseconds delay =
          AskedDelay(pu::http::RetryAfterOf(e)).value_or(DelayBeforeNextAttempt(policy, i));
      if (on_retry) on_retry(i + 1, e.what(), delay);
      std::this_thread::sleep_for(delay);
    }
  }
}

}  // namespace pu::core

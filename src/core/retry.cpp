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

// The peer's own word for how long to wait, in the seconds form the header allows. A date
// is the other form it allows, and parsing a clock here would buy nothing: when the words
// do not name a wait, the backoff below is the answer. A day is the ceiling, past which a
// hint stops being a wait and becomes the peer owning the process.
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

// Whether a failure is worth repeating. The set is stated here rather than derived, so a
// reader sees the whole retry posture in one switch and no category has to answer for it.
// A wire failure keeps the code its library gave it; the conditions it answers to are what
// this set reads, the same ones a refused connect names.
std::optional<std::chrono::milliseconds> BusinessRetryAfter(const std::system_error& e) {
  if (e.code() != pu::llm::make_error_code(pu::llm::errc::upstream_busy)) return std::nullopt;
  const std::string& named = pu::http::RetryAfterOf(e);
  if (!named.empty()) {
    if (auto asked = AskedDelay(named); asked.has_value()) return asked;
  }
  // Fallback: parse retry_after from body (for providers that put it there).
  const std::string& body = pu::http::BodyOf(e);
  if (!body.empty()) {
    if (const auto parsed = pu::llm::ParseUpstreamFailure(body); parsed.retry_after.has_value()) {
      return *parsed.retry_after;
    }
  }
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
               const std::function<void()>& attempt, const std::function<bool()>& may_retry) {
  const int attempts = std::max(1, policy.max_attempts);
  for (int i = 0;; ++i) {
    try {
      attempt();
      return;
    } catch (const std::system_error& e) {
    if (auto business_delay = BusinessRetryAfter(e); business_delay.has_value()) {
      if (i + 1 < attempts && (!may_retry || may_retry())) {
        if (on_retry) on_retry(i, e.what(), *business_delay);
        std::this_thread::sleep_for(*business_delay);
        continue;
      }
      throw;
    }
      // A failure this loop does not own -- one raised before a turn started, or by a tool
      // the turn ran -- carries its own code and passes straight through. A guard can also
      // stop a retry after output has reached the reader; the original failure stands.
      if (!WorthRepeating(e.code()) || (may_retry && !may_retry())) throw;
      const bool timed_out =
          e.code() == errc::timed_out || e.code() == std::errc::timed_out;
      const int allowed_attempts =
          timed_out ? std::min(attempts, std::max(1, policy.max_timeout_attempts)) : attempts;
      if (i + 1 >= allowed_attempts) throw;
      // The peer's own wait, when it named one, replaces the backoff: it knows its load
      // better than this doubling does.
      const std::chrono::milliseconds delay =
          AskedDelay(http::RetryAfterOf(e)).value_or(DelayBeforeNextAttempt(policy, i));
      if (on_retry) on_retry(i + 1, e.what(), delay);
      std::this_thread::sleep_for(delay);
    }
  }
}

}  // namespace pu::core

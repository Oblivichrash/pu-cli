// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/retry.hpp"

#include "pu/common/error.hpp"
#include "pu/llm/error.hpp"
#include "pu/net/error.hpp"
#include <system_error>

#include <algorithm>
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

// Whether a failure is worth repeating. The set is stated here rather than derived, so a
// reader sees the whole retry posture in one switch and no category has to answer for it.
bool WorthRepeating(const std::error_code& code) noexcept {
  return code == net::errc::unreachable || code == net::errc::timed_out ||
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
      // A failure this loop does not own -- one raised before a turn started, or by a tool
      // the turn ran -- carries its own code and passes straight through. A guard can also
      // stop a retry after output has reached the reader; the original failure stands.
      if (!WorthRepeating(e.code()) || i + 1 >= attempts || (may_retry && !may_retry())) throw;
      const auto delay = DelayBeforeNextAttempt(policy, i);
      if (on_retry) on_retry(i + 1, e.what(), delay);
      std::this_thread::sleep_for(delay);
    }
  }
}

}  // namespace pu::core

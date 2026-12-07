// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/retry.hpp"

#include "pu/error/condition.hpp"
#include "pu/error/classify.hpp"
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

void WithRetry(const RetryPolicy& policy, const RetryNotice& on_retry,
               const std::function<void()>& attempt) {
  const int attempts = std::max(1, policy.max_attempts);
  for (int i = 0;; ++i) {
    try {
      attempt();
      return;
    } catch (const std::system_error& e) {
      // Whether a failure is worth repeating is a property of the failure, decided once in
      // category().equivalent(). A failure this loop does not own -- one raised before a turn
      // started, or by a tool the turn ran -- carries its own code and passes straight through.
      if (!(e.code() == condition::transient) || i + 1 >= attempts) throw;
      const auto delay = DelayBeforeNextAttempt(policy, i);
      if (on_retry) on_retry(i + 1, e.what(), delay);
      std::this_thread::sleep_for(delay);
    }
  }
}

}  // namespace pu::core

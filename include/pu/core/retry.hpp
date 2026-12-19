// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <chrono>
#include <functional>
#include <optional>
#include <string>

namespace pu::core {

struct RetryPolicy {
  int max_attempts = 3;
  std::chrono::milliseconds initial_delay{500};
  std::chrono::milliseconds max_delay{8000};
  int max_timeout_attempts = 2;
};

std::chrono::milliseconds DelayBeforeNextAttempt(const RetryPolicy& policy, int attempt);

using RetryNotice = std::function<void(int attempt, const std::string& why,
                                       std::chrono::milliseconds delay)>;

// HTTP context available for retry decisions. Populated by caller via context_fn.
struct HttpRetryContext {
  std::string retry_after;     // Retry-After header value
  std::string body;            // Response body
  std::string business_code;   // Provider business error code
};

void WithRetry(const RetryPolicy& policy, const RetryNotice& on_retry,
               const std::function<void()>& attempt,
               const std::function<bool()>& may_retry = {});

// Overload with context extractor for HTTP-aware retry decisions.
// context_fn receives the caught system_error and returns optional context.
// Uses std::function to avoid template issues with local lambda types.
void WithRetry(const RetryPolicy& policy, const RetryNotice& on_retry,
               const std::function<void()>& attempt,
               const std::function<bool()>& may_retry,
               const std::function<HttpRetryContext(const std::system_error&)>& context_fn);

}  // namespace pu::core

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <system_error>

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

struct HttpRetryContext {
  std::string retry_after;
  std::string body;
  std::string business_code;
};

bool IsRetryable(const std::error_code& code) noexcept;

std::optional<std::chrono::milliseconds> RetryDelayFromContext(
    const std::system_error& error, const HttpRetryContext& context);

void WithRetry(const RetryPolicy& policy, const RetryNotice& on_retry,
               const std::function<void()>& attempt,
               const std::function<bool()>& may_retry = {});

void WithRetry(const RetryPolicy& policy, const RetryNotice& on_retry,
               const std::function<void()>& attempt,
               const std::function<bool()>& may_retry,
               const std::function<HttpRetryContext(const std::system_error&)>& context_fn);

}  // namespace pu::core

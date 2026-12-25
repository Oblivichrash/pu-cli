// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <chrono>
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

bool IsTimeout(const std::error_code& code) noexcept;

std::optional<std::chrono::milliseconds> AskedRetryDelay(const std::string& retry_after);

}  // namespace pu::core

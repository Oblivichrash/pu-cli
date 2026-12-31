// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::core {

// Provider outcomes learned from asking the provider. Values start at 1.
// `llm` raises them and `products` classifies upstream words into them, so the
// vocabulary sits below both.
enum class provider_errc {
  provider_refused = 1,
  provider_unavailable,
  rate_limited,
  bad_response,
  not_supported,
  incomplete_tool_call,
  request_too_large,
  upstream_busy,
};

const std::error_category& provider_category() noexcept;
std::error_code make_provider_error_code(provider_errc e) noexcept;

inline std::error_code make_error_code(provider_errc e) noexcept {
  return make_provider_error_code(e);
}

}  // namespace pu::core

namespace std {
template <>
struct is_error_code_enum<pu::core::provider_errc> : true_type {};
}  // namespace std

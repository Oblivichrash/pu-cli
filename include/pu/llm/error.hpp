// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::llm {

// Provider outcomes learned from asking the provider. Values start at 1.
enum class errc {
  provider_refused = 1,
  provider_unavailable,
  rate_limited,
  bad_response,
  not_supported,
  incomplete_tool_call,
  request_too_large,
  upstream_busy,
};

const std::error_category& category() noexcept;
std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::llm

namespace std {
template <>
struct is_error_code_enum<pu::llm::errc> : true_type {};
}  // namespace std

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::core {

// Failures raised by the lowest layer; foreign codes cross unchanged. Values start at 1.
enum class errc {
  cancelled = 1,
  interrupted,
  invalid_url,
  sandbox_refused,
  timed_out,
  tls_failed,
  invalid_request,
};

const std::error_category& category() noexcept;
std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::core

namespace std {
template <>
struct is_error_code_enum<pu::core::errc> : true_type {};
}  // namespace std

// Configuration failures are a low-level vocabulary: llm, products, config and
// runtime all raise them, so the words and the category live beside `pu.core`'s
// own. `pu::config` keeps the spelling callers already use.
namespace pu::config {

enum class errc {
  invalid_config = 1,
};

const std::error_category& category() noexcept;
std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::config

namespace std {
template <>
struct is_error_code_enum<pu::config::errc> : true_type {};
}  // namespace std

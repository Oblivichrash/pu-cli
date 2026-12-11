// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::core {

// Failures owned by the lowest layer: a turn was stopped, a signal arrived, or a caller named
// a URL this build cannot read, or a tool call the sandbox refused. Higher layers translate what they learn here into their own
// domain failures when they have more context.
enum class errc {
  cancelled,
  interrupted,
  invalid_url,
  sandbox_refused,
};

const std::error_category& category() noexcept;
std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::core

namespace std {
template <>
struct is_error_code_enum<pu::core::errc> : true_type {};
}  // namespace std

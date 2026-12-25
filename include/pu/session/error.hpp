// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::session {

// Session and setting refusals. Values start at 1.
enum class errc {
  invalid_value = 1,
  state_conflict,
};

const std::error_category& category() noexcept;
std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::session

namespace std {
template <>
struct is_error_code_enum<pu::session::errc> : true_type {};
}  // namespace std

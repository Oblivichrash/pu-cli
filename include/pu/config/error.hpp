// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::config {

// Configuration failures. Values start at 1 so no code reads as false.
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

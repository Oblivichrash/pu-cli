// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::serve {

// Refusals only a serve route can make. Values start at 1.
enum class errc {
  invalid_body = 1,
  no_such_turn,
  no_active_session,
};

const std::error_category& category() noexcept;
std::error_code make_error_code(errc e) noexcept;

// The HTTP status a serve route answers for a failure code.
unsigned status_for(const std::error_code& code) noexcept;

}  // namespace pu::serve

namespace std {
template <>
struct is_error_code_enum<pu::serve::errc> : true_type {};
}  // namespace std

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::serve {

// What a route refuses that no other layer could refuse, because only a route knows it is
// answering one: a body that is not the shape this route reads, a name the table does not
// carry, a turn the session never had.
//
// The category answers default_error_condition() with the code's own identity, so a code
// compares equal to its enumerator and to nothing else; there is no mapping to std::errc.
enum class errc {
  invalid_body,
  unknown_protocol,
  unknown_vendor,
  no_such_turn,
  no_active_session,
};

const std::error_category& category() noexcept;
std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::serve

namespace std {
template <>
struct is_error_code_enum<pu::serve::errc> : true_type {};
}  // namespace std

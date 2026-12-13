// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::session {

// What a session and its settings can refuse: a value outside the range the provider reads,
// a name no setting carries, a turn asked for on a session that has none.
//
// The category answers default_error_condition() with the code's own identity, so a code
// compares equal to its enumerator and to nothing else; there is no mapping to std::errc.
enum class errc {
  invalid_value = 1,    // a setting the caller wrote is outside what this session reads
  state_conflict,   // the session is mid-turn: a tool call is still pending
};
//
// The enumerators start at one: zero is what a default-constructed error_code carries,
// and a failure whose value were zero would read as false wherever a code is tested for
// truth.

const std::error_category& category() noexcept;
std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::session

namespace std {
template <>
struct is_error_code_enum<pu::session::errc> : true_type {};
}  // namespace std

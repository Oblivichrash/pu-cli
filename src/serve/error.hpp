// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::serve {

// What a route refuses that no other layer could refuse, because only a route knows it is
// answering one: a body that is not the shape this route reads, or a turn the session never
// had.
//
// The category answers default_error_condition() with the code's own identity, so a code
// compares equal to its enumerator and to nothing else; there is no mapping to std::errc.
enum class errc {
  invalid_body = 1,
  no_such_turn,
  no_active_session,
};
//
// The enumerators start at one: zero is what a default-constructed error_code carries,
// and a failure whose value were zero would read as false wherever a code is tested for
// truth.

const std::error_category& category() noexcept;
std::error_code make_error_code(errc e) noexcept;

// The HTTP status a route answers with. This is a route decision: a code names what
// happened, and this boundary says what a client should hear for it.
unsigned status_for(const std::error_code& code) noexcept;

}  // namespace pu::serve

namespace std {
template <>
struct is_error_code_enum<pu::serve::errc> : true_type {};
}  // namespace std

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::net {

// What failed below the protocol: a socket that would not open, a budget that ran out, a
// certificate that did not verify, or a request this client refuses before it leaves.
//
// The category answers default_error_condition() with the code's own identity, so a code
// compares equal to its enumerator and to nothing else: `code == net::errc::timed_out`
// holds, and no cross-category mapping table exists to keep in step.
enum class errc {
  unreachable = 1,
  timed_out,
  tls_failed,
  invalid_request,  // a request this layer refuses before it leaves: a scheme, a host
};
//
// The enumerators start at one: zero is what a default-constructed error_code carries,
// and a failure whose value were zero would read as false wherever a code is tested for
// truth.

const std::error_category& category() noexcept;
std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::net

namespace std {
template <>
struct is_error_code_enum<pu::net::errc> : true_type {};
}  // namespace std

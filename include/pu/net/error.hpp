// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::net {

// What this project knows about a connection that the rest of it does not need to know: a
// socket that would not open, a budget that ran out, a certificate that did not verify.
//
// The category answers default_error_condition() with the code's own identity, so a code
// compares equal to its enumerator and to nothing else: `code == net::errc::timed_out`
// holds, and no cross-category mapping table exists to keep in step.
enum class errc {
  unreachable,
  timed_out,
  tls_failed,
  refused,          // an HTTP status the endpoint answered, not a socket failure
  bad_response,     // a body this protocol has no shape for
  invalid_request,  // a request this layer refuses before it leaves: a scheme, a host
};

const std::error_category& category() noexcept;
std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::net

namespace std {
template <>
struct is_error_code_enum<pu::net::errc> : true_type {};
}  // namespace std

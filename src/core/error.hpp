// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::core {

// Failures owned by the lowest layer: a turn was stopped, a signal arrived, a caller named
// a URL this build cannot read, a tool call the sandbox refused, or a condition only the
// client itself can detect -- a budget it set expired, TLS certificate material failed, or
// a request it refuses before it leaves. A wire failure the library raised keeps the code
// that library gave it and crosses as it is; this category never relabels one.
enum class errc {
  cancelled = 1,
  interrupted,
  invalid_url,
  sandbox_refused,
  timed_out,        // the deadline this client set on the request expired
  tls_failed,       // certificate material this client reads or trusts failed
  invalid_request,  // a request this client refuses before it leaves: a scheme, a host
};
//
// The enumerators start at one: zero is what a default-constructed error_code carries,
// and a failure whose value were zero would read as false wherever a code is tested for
// truth.

const std::error_category& category() noexcept;
std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::core

namespace std {
template <>
struct is_error_code_enum<pu::core::errc> : true_type {};
}  // namespace std

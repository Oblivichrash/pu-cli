// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

#include "pu/error/ranges.hpp"

namespace pu::net {

// What this project knows about a connection that the rest of it does not need to know: a
// socket that would not open, a budget that ran out, a certificate that did not verify.
enum class errc {
  unreachable,
  timed_out,
  tls_failed,
};

std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::net

namespace std {
template <>
struct is_error_code_enum<pu::net::errc> : true_type {};
}  // namespace std

namespace pu::net {
static_assert(static_cast<int>(errc::tls_failed) < kLlmBase - kNetBase,
              "pu::net::errc outgrew its range; raise kLlmBase");
}  // namespace pu::net

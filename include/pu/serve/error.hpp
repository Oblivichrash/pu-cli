// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

#include "pu/error/ranges.hpp"

namespace pu::serve {

// What a route refuses that no other layer could refuse, because only a route knows it is
// answering one: a body that is not the shape this route reads, a name the table does not
// carry, a turn the session never had.
enum class errc {
  invalid_body,
  unknown_protocol,
  unknown_vendor,
  no_such_turn,
};

std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::serve

namespace std {
template <>
struct is_error_code_enum<pu::serve::errc> : true_type {};
}  // namespace std

namespace pu::serve {
static_assert(static_cast<int>(errc::no_such_turn) < kMcpBase - kServeBase,
              "pu::serve::errc outgrew its range; raise kMcpBase");
}  // namespace pu::serve

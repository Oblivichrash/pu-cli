// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::common {

// The three failures whose meaning belongs to the process rather than to a layer: the caller
// stopped the work, a signal did, or the sandbox refused it. Every module may raise them;
// no module owns them.
//
// The category answers default_error_condition() with the code's own identity, so a code
// compares equal to its enumerator and to nothing else; there is no mapping to std::errc.
enum class errc {
  cancelled,
  interrupted,
  sandbox_refused,
};

const std::error_category& category() noexcept;
std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::common

namespace std {
template <>
struct is_error_code_enum<pu::common::errc> : true_type {};
}  // namespace std

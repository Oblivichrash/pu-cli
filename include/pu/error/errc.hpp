// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

#include "pu/error/ranges.hpp"

namespace pu {

// Failures any layer may raise: the ones whose name says what the caller got wrong, or that
// nothing about the layer that raised them is worth saying.
//
// A module that has a failure only it can name -- a TLS handshake, a provider's refusal, a turn
// that does not exist -- names it in its own namespace. This enum holds what remains.
//
// The groups are for the reader. What an error *is* belongs here; what a caller should *do*
// about it belongs to `condition`, and is decided once in category().equivalent().
enum class errc {
  // Fix it; a retry cannot help.
  invalid_config,
  invalid_request,
  invalid_url,
  invalid_json,
  not_supported,
  io_failure,

  // Change the command or the policy.
  sandbox_refused,

  // Neither a retry nor a fix.
  cancelled,
  interrupted,
};

const std::error_category& category() noexcept;

// The ADL hook that lets `errc` stand wherever a std::error_code is wanted, so a throw reads
// `std::system_error{errc::invalid_config, "..."}` rather than naming a category.
std::error_code make_error_code(errc e) noexcept;

}  // namespace pu

// The specialization has to sit beside the enum, in this header. A translation unit that sees
// `errc` but not this specialization compiles `std::system_error{errc::cancelled, "..."}` as an
// error and `std::system_error{std::error_code(errc::cancelled), "..."}` as fine, so splitting
// them produces a failure that reads like a missing include rather than a missing
// specialization.
namespace std {
template <>
struct is_error_code_enum<pu::errc> : true_type {};
}  // namespace std

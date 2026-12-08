// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::llm {

// What a provider can do to a turn that this project only learns from asking it. A vendor's
// own words for a refusal are its own; these say what became of the request.
//
// The category answers default_error_condition() with the code's own identity, so a code
// compares equal to its enumerator and to nothing else; there is no mapping to std::errc.
enum class errc {
  provider_refused,
  provider_unavailable,
  rate_limited,
  bad_response,
  not_supported,  // the vendor, or this build of its protocol, cannot carry what the turn asks
};

const std::error_category& category() noexcept;
std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::llm

namespace std {
template <>
struct is_error_code_enum<pu::llm::errc> : true_type {};
}  // namespace std

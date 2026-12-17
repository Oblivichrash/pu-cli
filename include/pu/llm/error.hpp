// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::llm {

// What a provider can do to a turn that this project only learns from asking it. A product's
// own words for a refusal are its own; these say what became of the request.
//
// The category answers default_error_condition() with the code's own identity, so a code
// compares equal to its enumerator and to nothing else; there is no mapping to std::errc.
enum class errc {
  provider_refused = 1,        // the provider answered 4xx to a request this build sent
  provider_unavailable,    // the provider answered 5xx, or could not be reached
  rate_limited,            // the provider answered 408 or 429
  bad_response,            // the provider answered something this protocol has no shape for
  not_supported,           // the product, or this build of its protocol, cannot carry the turn
  incomplete_tool_call,    // output tokens ran out before a tool call was complete
  request_too_large,       // the model or the upstream rejects the context as too long
  upstream_busy,           // the upstream says the request can be repeated later
};
//
// The enumerators start at one: zero is what a default-constructed error_code carries,
// and a failure whose value were zero would read as false wherever a code is tested for
// truth.

const std::error_category& category() noexcept;
std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::llm

namespace std {
template <>
struct is_error_code_enum<pu::llm::errc> : true_type {};
}  // namespace std

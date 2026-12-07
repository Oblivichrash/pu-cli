// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

#include "pu/error/ranges.hpp"

namespace pu::llm {

// What a provider can do to a turn that this project only learns from asking it. A vendor's
// own words for a refusal are its own; these say what became of the request.
enum class errc {
  provider_refused,
  provider_unavailable,
  rate_limited,
  bad_response,
};

std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::llm

namespace std {
template <>
struct is_error_code_enum<pu::llm::errc> : true_type {};
}  // namespace std

namespace pu::llm {
static_assert(static_cast<int>(errc::bad_response) < kServeBase - kLlmBase,
              "pu::llm::errc outgrew its range; raise kServeBase");
}  // namespace pu::llm

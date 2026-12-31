// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

// Provider outcomes are a shared vocabulary: `llm` raises them and `products`
// classifies upstream words into them, so the enumerator lives in `core` and
// `pu::llm` keeps the spelling callers already use.
#include "pu/core/provider_error.hpp"

namespace pu::llm {

using errc = core::provider_errc;

using core::make_provider_error_code;
using core::provider_category;

inline const std::error_category& category() noexcept { return provider_category(); }
inline std::error_code make_error_code(errc e) noexcept {
  return make_provider_error_code(e);
}

}  // namespace pu::llm

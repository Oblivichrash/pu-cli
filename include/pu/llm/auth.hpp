// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// The auth vocabulary lives in `core/auth.hpp`: `llm` sends it and `products`
// declares it on routes, so it cannot belong to either. Callers that spell
// `llm::AuthSpec` keep working through these aliases.
#include "pu/core/auth.hpp"

namespace pu::llm {

using core::AnthropicAuth;
using core::AuthHeaders;
using core::AuthScheme;
using core::AuthSpec;
using core::BearerAuth;

}  // namespace pu::llm

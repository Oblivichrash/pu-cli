// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include <array>

namespace pu::products {
namespace {

const std::array<products::RouteSpec, 1> kRoutes = {{
    ListedRoute(products::Protocol::kMessages, "https://api.anthropic.com/v1",
                &MakeAnthropicRoute, products::ReasoningControl::kBudget),
}};

const std::array<products::Product, 1> kProduct = {{
    products::Product{
        .id = products::ProductId::kAnthropic,
        .name = "anthropic",
        .api_key_env = "ANTHROPIC_API_KEY",
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const products::Product> AnthropicRows() { return kProduct; }

}  // namespace pu::products

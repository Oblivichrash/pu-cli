// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include <array>

namespace pu::products {
namespace {

const std::array<model::RouteSpec, 1> kRoutes = {{
    ListedRoute(model::Protocol::kMessages, "https://api.anthropic.com/v1",
                &MakeAnthropicRoute, model::ReasoningControl::kBudget),
}};

const std::array<model::Product, 1> kProduct = {{
    model::Product{
        .id = model::ProductId::kAnthropic,
        .name = "anthropic",
        .api_key_env = "ANTHROPIC_API_KEY",
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const model::Product> AnthropicRows() { return kProduct; }

}  // namespace pu::products

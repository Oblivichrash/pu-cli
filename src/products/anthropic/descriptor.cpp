// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include <array>

namespace pu::products {
namespace {

const std::array<products::RouteSpec, 1> kRoutes = {{
    ListedRoute(products::Protocol::kMessages, "https://api.anthropic.com/v1",
                &MakeAnthropicRoute, products::ReasoningControl::kBudget),
}};

}  // namespace

std::span<const products::Product> AnthropicRows() {
  static const products::Product product = MakeProduct(
      products::ProductId::kAnthropic, "anthropic", "ANTHROPIC_API_KEY", kRoutes);
  return {&product, 1};
}

}  // namespace pu::products

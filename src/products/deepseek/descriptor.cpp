// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include <array>

namespace pu::products {
namespace {

const std::array<products::RouteSpec, 1> kRoutes = {{
    ListedRoute(products::Protocol::kChatCompletions, "https://api.deepseek.com/v1",
                &MakeDeepSeekRoute, products::ReasoningControl::kEffort),
}};

}  // namespace

std::span<const products::Product> DeepSeekRows() {
  static const products::Product product = MakeProduct(
      products::ProductId::kDeepSeek, "deepseek", "DEEPSEEK_API_KEY", kRoutes);
  return {&product, 1};
}

}  // namespace pu::products

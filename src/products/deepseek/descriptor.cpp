// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include <array>

namespace pu::products {
namespace {

const std::array<products::RouteSpec, 1> kRoutes = {{
    ListedRoute(products::Protocol::kChatCompletions, "https://api.deepseek.com/v1",
                &MakeDeepSeekRoute, products::ReasoningControl::kEffort),
}};

const std::array<products::Product, 1> kProduct = {{
    products::Product{
        .id = products::ProductId::kDeepSeek,
        .name = "deepseek",
        .api_key_env = "DEEPSEEK_API_KEY",
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const products::Product> DeepSeekRows() { return kProduct; }

}  // namespace pu::products

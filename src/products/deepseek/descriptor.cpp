// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include <array>

namespace pu::products {
namespace {

const std::array<model::RouteSpec, 1> kRoutes = {{
    ListedRoute(model::Protocol::kChatCompletions, "https://api.deepseek.com/v1",
                &MakeDeepSeekRoute, model::ReasoningControl::kEffort),
}};

const std::array<model::Product, 1> kProduct = {{
    model::Product{
        .id = model::ProductId::kDeepSeek,
        .name = "deepseek",
        .api_key_env = "DEEPSEEK_API_KEY",
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const model::Product> DeepSeekRows() { return kProduct; }

}  // namespace pu::products

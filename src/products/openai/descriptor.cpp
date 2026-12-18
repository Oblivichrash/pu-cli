// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include <array>

namespace pu::products {
namespace {

const std::array<products::RouteSpec, 2> kRoutes = {{
    ListedRoute(products::Protocol::kChatCompletions, "https://api.openai.com/v1",
                &MakeOpenAiRoute, products::ReasoningControl::kEffort),
    ListedRoute(products::Protocol::kResponses, "https://api.openai.com/v1",
                &MakeOpenAiRoute, products::ReasoningControl::kEffort),
}};

const std::array<products::Product, 1> kProduct = {{
    products::Product{
        .id = products::ProductId::kOpenAI,
        .name = "openai",
        .api_key_env = "OPENAI_API_KEY",
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const products::Product> OpenAIRows() { return kProduct; }

}  // namespace pu::products

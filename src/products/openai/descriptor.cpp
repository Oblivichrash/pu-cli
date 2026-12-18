// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include <array>

namespace pu::products {
namespace {

const std::array<model::RouteSpec, 2> kRoutes = {{
    ListedRoute(model::Protocol::kChatCompletions, "https://api.openai.com/v1",
                &MakeOpenAiRoute, model::ReasoningControl::kEffort),
    ListedRoute(model::Protocol::kResponses, "https://api.openai.com/v1",
                &MakeOpenAiRoute, model::ReasoningControl::kEffort),
}};

const std::array<model::Product, 1> kProduct = {{
    model::Product{
        .id = model::ProductId::kOpenAI,
        .name = "openai",
        .api_key_env = "OPENAI_API_KEY",
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const model::Product> OpenAIRows() { return kProduct; }

}  // namespace pu::products

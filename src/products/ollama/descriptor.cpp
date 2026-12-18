// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include <array>

namespace pu::products {
namespace {

const std::array<products::RouteSpec, 2> kRoutes = {{
    ListedRoute(products::Protocol::kOllamaNative, "http://localhost:11434",
                &MakeOllamaNativeRoute, products::ReasoningControl::kEffort,
                products::KeyRequirement::kOptional),
    ListedRoute(products::Protocol::kChatCompletions, "https://ollama.com/v1",
                &MakeOllamaCloudRoute, products::ReasoningControl::kEffort),
}};

const std::array<products::Product, 1> kProduct = {{
    products::Product{
        .id = products::ProductId::kOllama,
        .name = "ollama",
        .api_key_env = "OLLAMA_API_KEY",
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const products::Product> OllamaRows() { return kProduct; }

}  // namespace pu::products

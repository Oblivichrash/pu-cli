// SPDX-License-Identifier: GPL-3.0-only
#include "products/product_support.hpp"

#include <array>

namespace pu::products {
namespace {

const std::array<model::RouteSpec, 2> kRoutes = {{
    ListedRoute(model::Protocol::kOllamaNative, "http://localhost:11434", kLevelKey,
                OllamaEfforts, model::KeyRequirement::kOptional),
    ListedRoute(model::Protocol::kChatCompletions, "https://ollama.com/v1", kLevelKey,
                CloudEfforts),
}};

const std::array<model::Product, 1> kProduct = {{
    model::Product{
        .id = model::ProductId::kOllama,
        .name = "ollama",
        .api_key_env = "OLLAMA_API_KEY",
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const model::Product> OllamaRows() { return kProduct; }

}  // namespace pu::products

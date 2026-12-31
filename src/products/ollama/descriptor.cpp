// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include <array>

namespace pu::products {
namespace {

const std::array<products::RouteSpec, 2> kRoutes = {{
    EchoingRoute(products::Protocol::kOllamaNative, "http://localhost:11434",
                 &MakeOllamaNativeRoute, products::ReasoningControl::kEffort,
                 products::kEchoToolCalls, products::KeyRequirement::kOptional),
    ListedRoute(products::Protocol::kChatCompletions, "https://ollama.com/v1",
                &MakeOllamaCloudRoute, products::ReasoningControl::kEffort),
}};

}  // namespace

std::span<const products::Product> OllamaRows() {
  static const products::Product product = MakeProduct(
      products::ProductId::kOllama, "ollama", "OLLAMA_API_KEY", kRoutes);
  return {&product, 1};
}

}  // namespace pu::products

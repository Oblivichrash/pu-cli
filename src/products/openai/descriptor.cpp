// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include <array>

namespace pu::products {
namespace {

const std::array<products::RouteSpec, 2> kRoutes = {{
    ListedRoute(products::Protocol::kChatCompletions, "https://api.openai.com/v1",
                &MakeOpenAiRoute, products::ReasoningControl::kEffort),
    {
        .protocol = products::Protocol::kResponses,
        .default_address = "https://api.openai.com/v1",
        .make_adapter = &MakeOpenAiRoute,
        .transcription_path = {},
        .key_requirement = products::KeyRequirement::kRequired,
        .reasoning_control = products::ReasoningControl::kEffort,
        .server_state = false,
        .auth = std::nullopt,
    },
}};

}  // namespace

std::span<const products::Product> OpenAIRows() {
  static const products::Product product = MakeProduct(
      products::ProductId::kOpenAI, "openai", "OPENAI_API_KEY", kRoutes);
  return {&product, 1};
}

}  // namespace pu::products

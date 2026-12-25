// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include <array>

namespace pu::products {
namespace {

const std::array<products::RouteSpec, 1> kRoutes = {{
    {
        .protocol = products::Protocol::kChatCompletions,
        .default_address = "http://127.0.0.1:9931/v1",
        .make_adapter = &MakeLlamaCppRoute,
        .transcription_path = "/audio/transcriptions",
        .key_requirement = products::KeyRequirement::kOptional,
        .reasoning_control = products::ReasoningControl::kEffort,
        .server_state = std::nullopt,
        .auth = std::nullopt,
    },
}};

}  // namespace

std::span<const products::Product> LlamaCppRows() {
  static const products::Product product = MakeProduct(
      products::ProductId::kLlamaCpp, "llamacpp", "LLAMA_API_KEY", kRoutes);
  return {&product, 1};
}

}  // namespace pu::products

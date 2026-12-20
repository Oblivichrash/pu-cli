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
    },
}};

const std::array<products::Product, 1> kProduct = {{
    products::Product{
        .id = products::ProductId::kLlamaCpp,
        .name = "llamacpp",
        .api_key_env = "LLAMA_API_KEY",
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const products::Product> LlamaCppRows() { return kProduct; }

}  // namespace pu::products

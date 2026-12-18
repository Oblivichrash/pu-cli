// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include <array>

namespace pu::products {
namespace {

const std::array<model::RouteSpec, 1> kRoutes = {{
    {
        .protocol = model::Protocol::kChatCompletions,
        .default_address = "http://localhost:8080/v1",
        .transcription_path = "/audio/transcriptions",
        .key_requirement = model::KeyRequirement::kOptional,
        .keys = kLevelKey,
        .effort_names = CloudEfforts,
    },
}};

const std::array<model::Product, 1> kProduct = {{
    model::Product{
        .id = model::ProductId::kLlamaCpp,
        .name = "llamacpp",
        .api_key_env = "LLAMA_API_KEY",
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const model::Product> LlamaCppRows() { return kProduct; }

}  // namespace pu::products

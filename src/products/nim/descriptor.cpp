// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include <array>

namespace pu::products {
namespace {

const std::array<model::RouteSpec, 2> kRoutes = {{
    ListedRoute(model::Protocol::kChatCompletions, "https://integrate.api.nvidia.com/v1",
                &MakeNimRoute, model::ReasoningControl::kEffort),
    ListedRoute(model::Protocol::kResponses, "https://integrate.api.nvidia.com/v1",
                &MakeNimRoute, model::ReasoningControl::kEffort),
}};

const std::array<model::Product, 1> kProduct = {{
    model::Product{
        .id = model::ProductId::kNim,
        .name = "nim",
        .api_key_env = "NVIDIA_API_KEY",
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const model::Product> NimRows() { return kProduct; }

}  // namespace pu::products

// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include <array>

namespace pu::products {
namespace {

const std::array<products::RouteSpec, 2> kRoutes = {{
    ListedRoute(products::Protocol::kChatCompletions, "https://integrate.api.nvidia.com/v1",
                &MakeNimRoute, products::ReasoningControl::kEffort),
    {
        .protocol = products::Protocol::kResponses,
        .default_address = "https://integrate.api.nvidia.com/v1",
        .make_adapter = &MakeNimRoute,
        .transcription_path = {},
        .billing = {products::BillingKind::kReported, "cost", "usd"},
        .key_requirement = products::KeyRequirement::kRequired,
        .reasoning_control = products::ReasoningControl::kEffort,
    },
}};

const std::array<products::Product, 1> kProduct = {{
    products::Product{
        .id = products::ProductId::kNim,
        .name = "nim",
        .api_key_env = "NVIDIA_API_KEY",
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const products::Product> NimRows() { return kProduct; }

}  // namespace pu::products

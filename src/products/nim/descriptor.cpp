// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include <array>

namespace pu::products {
namespace {

const std::array<products::RouteSpec, 2> kRoutes = {{
    ListedRoute(products::Protocol::kChatCompletions, "https://integrate.api.nvidia.com/v1",
                &MakeNimRoute, products::ReasoningControl::kEffort,
                products::KeyRequirement::kRequired),
    {
        .protocol = products::Protocol::kResponses,
        .default_address = "https://integrate.api.nvidia.com/v1",
        .make_adapter = &MakeNimRoute,
        .transcription_path = {},
        .key_requirement = products::KeyRequirement::kRequired,
        .reasoning_control = products::ReasoningControl::kEffort,
        .server_state = false,
    },
}};

}  // namespace

std::span<const products::Product> NimRows() {
  static const products::Product product = [] {
    products::Product p = MakeProduct(
        products::ProductId::kNim, "nim", "NVIDIA_API_KEY", kRoutes);
    p.billing = {products::BillingKind::kReported, "cost", "usd"};
    return p;
  }();
  return {&product, 1};
}

}  // namespace pu::products

// SPDX-License-Identifier: GPL-3.0-only
#include "products/product_support.hpp"

#include <array>
#include <string_view>
#include <vector>

namespace pu::products {
namespace {

constexpr std::string_view kEfforts[] = {
    "none", "minimal", "low", "medium", "high", "xhigh", "max",
};

std::vector<std::string> NimEfforts() {
  return Words(kEfforts);
}

const std::array<model::RouteSpec, 2> kRoutes = {{
    ListedRoute(model::Protocol::kChatCompletions, "https://integrate.api.nvidia.com/v1",
                kLevelKey, NimEfforts),
    ListedRoute(model::Protocol::kResponses, "https://integrate.api.nvidia.com/v1", kLevelKey,
                NimEfforts),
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

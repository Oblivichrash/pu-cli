// SPDX-License-Identifier: GPL-3.0-only
#include "vendors/vendor_support.hpp"

#include <array>
#include <string_view>
#include <vector>

namespace pu::vendors {
namespace {

constexpr std::string_view kEfforts[] = {
    "none", "minimal", "low", "medium", "high", "xhigh", "max",
};

std::vector<std::string> NvidiaEfforts() {
  return Words(kEfforts);
}

const std::array<model::RouteSpec, 2> kRoutes = {{
    ListedRoute(model::Protocol::kChatCompletions, "https://integrate.api.nvidia.com/v1",
                kLevelKey, NvidiaEfforts),
    ListedRoute(model::Protocol::kResponses, "https://integrate.api.nvidia.com/v1", kLevelKey,
                NvidiaEfforts),
}};

const std::array<model::Vendor, 1> kVendor = {{
    model::Vendor{
        .id = model::VendorId::kNim,
        .name = "nvidia",
        .api_key_env = "NVIDIA_API_KEY",
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const model::Vendor> NvidiaRows() { return kVendor; }

}  // namespace pu::vendors

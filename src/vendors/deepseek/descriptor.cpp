// SPDX-License-Identifier: GPL-3.0-only
#include "vendors/vendor_support.hpp"

#include <array>

namespace pu::vendors {
namespace {

const std::array<model::RouteSpec, 1> kRoutes = {{
    ListedRoute(model::Protocol::kChatCompletions, "https://api.deepseek.com/v1", kLevelKey,
                CloudEfforts),
}};

const std::array<model::Vendor, 1> kVendor = {{
    model::Vendor{
        .id = model::VendorId::kDeepSeek,
        .name = "deepseek",
        .api_key_env = "DEEPSEEK_API_KEY",
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const model::Vendor> DeepSeekRows() { return kVendor; }

}  // namespace pu::vendors

// SPDX-License-Identifier: GPL-3.0-only
#include "vendors/vendor_support.hpp"

#include <array>

namespace pu::vendors {
namespace {

const std::array<model::RouteSpec, 1> kRoutes = {{
    ListedRoute(model::Protocol::kMessages, "https://api.anthropic.com/v1", kBudgetKey),
}};

const std::array<model::Vendor, 1> kVendor = {{
    model::Vendor{
        .id = model::VendorId::kAnthropic,
        .name = "anthropic",
        .api_key_env = "ANTHROPIC_API_KEY",
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const model::Vendor> AnthropicRows() { return kVendor; }

}  // namespace pu::vendors

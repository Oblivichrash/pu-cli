// SPDX-License-Identifier: GPL-3.0-only
#include "vendors/vendor_support.hpp"

#include <array>

namespace pu::vendors {
namespace {

const std::array<model::RouteSpec, 1> kRoutes = {{
    ListedRoute(model::Protocol::kOllamaNative, "http://localhost:11434", kLevelKey, OllamaEfforts),
}};

const std::array<model::Vendor, 1> kVendor = {{
    model::Vendor{
        .id = model::VendorId::kOllama,
        .name = "ollama",
        .api_key_env = "OLLAMA_API_KEY",
        .key_required = false,
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const model::Vendor> OllamaRows() { return kVendor; }

}  // namespace pu::vendors

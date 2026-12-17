// SPDX-License-Identifier: GPL-3.0-only
#include "vendors/vendor_support.hpp"

#include "pu/core/uuid.hpp"
#include "pu/llm/model_listing.hpp"

#include <array>
#include <memory>
#include <string>
#include <vector>

namespace pu::vendors {
namespace {

constexpr std::array<std::string_view, 9> kRequestHeaders = {
    "X-Requested-With: XMLHttpRequest",
    "X-Domain: www.codebuddy.ai",
    "X-Product: SaaS",
    "X-Agent-Intent: craft",
    "X-IDE-Type: CLI",
    "X-IDE-Name: CLI",
    "X-IDE-Version: 1.0.7",
    "User-Agent: CLI/1.0.7 CodeBuddy/1.0.7",
    "x-stainless-lang: js",
};

std::vector<std::string> TurnHeaders(std::string_view conversation_id) {
  const auto hex_id = [] {
    std::string hex;
    hex.reserve(32);
    for (const char c : pu::uuid::Generate()) {
      if (c != '-') hex += c;
    }
    return hex;
  };
  return {
      "X-Conversation-ID: " + std::string(conversation_id),
      "X-Conversation-Request-ID: " + hex_id(),
      "X-Conversation-Message-ID: " + hex_id(),
      "X-Request-ID: " + hex_id(),
      "X-User-Id: " + pu::uuid::Generate(),
      "x-stainless-package-version: 5.10.1",
      "x-stainless-runtime: node",
  };
}

std::vector<std::string> ListingHeaders() {
  std::vector<std::string> headers;
  for (const std::string_view line : kRequestHeaders) headers.emplace_back(line);
  const std::vector<std::string> turn = TurnHeaders(pu::uuid::Generate());
  headers.insert(headers.end(), turn.begin(), turn.end());
  return headers;
}

std::unique_ptr<pu::llm::ModelLister> MakeListing() {
  return std::make_unique<pu::llm::TencentModelLister>(ListingHeaders());
}

const std::array<model::RouteSpec, 1> kRoutes = {{
    {
        .protocol = model::Protocol::kChatCompletions,
        .default_address = "https://www.workbuddy.cn/v2",
        .make_listing = &MakeListing,
        .listing_headers = &ListingHeaders,
        .transcription_path = {},
        .attachments = ProtocolSpecFor(model::Protocol::kChatCompletions).attachments,
        .static_headers = kRequestHeaders,
        .per_turn_headers = &TurnHeaders,
        .billing = {model::BillingKind::kReported, "credit", "credits"},
        .keys = kLevelKey,
        .workbuddy_payload = true,
        .effort_names = CloudEfforts,
    },
}};

const std::array<model::Vendor, 1> kVendor = {{
    model::Vendor{
        .id = model::VendorId::kTencent,
        .name = "tencent",
        .api_key_env = "TENCENT_API_KEY",
        .prefixes_agent_name = true,
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const model::Vendor> TencentRows() { return kVendor; }

}  // namespace pu::vendors

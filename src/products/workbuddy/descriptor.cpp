// SPDX-License-Identifier: GPL-3.0-only
#include "products/product_support.hpp"

#include "pu/core/uuid.hpp"
#include "products/workbuddy/catalog.hpp"
#include "products/workbuddy/payload.hpp"
#include "products/workbuddy/reasoning.hpp"

#include "pu/llm/model_factory.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <vector>

namespace pu::products {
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

// What one of this product's own business codes says became of the request. The
// table is the product's; nothing outside src/products reads it.
llm::errc BusinessKind(std::string_view code) {
  static constexpr std::string_view kRepeatable[] = {
      "14003", "6001", "6002", "6005", "6006", "6020",
  };
  static constexpr std::string_view kRefusal[] = {
      "6021", "6022", "6004", "11128", "11140", "12153",
  };
  static constexpr std::string_view kContextOverflow[] = {"11115"};
  const auto named = [&](const auto& table) {
    return std::find(std::begin(table), std::end(table), code) != std::end(table);
  };
  if (named(kContextOverflow)) return llm::errc::request_too_large;
  if (named(kRefusal)) return llm::errc::provider_refused;
  if (named(kRepeatable)) return llm::errc::upstream_busy;
  return llm::errc{};
}

std::unique_ptr<pu::llm::ModelLister> MakeListing() {
  return std::make_unique<WorkBuddyModelLister>(ListingHeaders());
}

std::vector<std::string> SupportedEfforts(
    const model::ModelBinding& cfg, const std::shared_ptr<pu::http::HttpClient>& http) {
  try {
    for (const model::ModelEntry& entry : llm::ListModels(cfg, *http)) {
      if (entry.id == cfg.model) return entry.caps.efforts;
    }
  } catch (const std::exception&) {
    return {};
  }
  return {};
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
        .normalize_request = &NormalizeWorkBuddyRequest,
        .business_kind = &BusinessKind,
        .effort_names = CloudEfforts,
        .supported_efforts = &SupportedEfforts,
        .normalize_reasoning = &NormalizeWorkBuddyReasoning,
    },
}};

const std::array<model::Product, 1> kProduct = {{
    model::Product{
        .id = model::ProductId::kWorkBuddy,
        .name = "workbuddy",
        .api_key_env = "TENCENT_API_KEY",
        .prefixes_agent_name = true,
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const model::Product> WorkBuddyRows() { return kProduct; }

}  // namespace pu::products

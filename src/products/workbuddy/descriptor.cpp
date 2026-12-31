// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include "pu/core/content.hpp"
#include "products/catalogue.hpp"
#include "products/workbuddy/catalog.hpp"
#include "products/workbuddy/payload.hpp"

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
core::provider_errc BusinessKind(std::string_view code) {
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
  if (named(kContextOverflow)) return core::provider_errc::request_too_large;
  if (named(kRefusal)) return core::provider_errc::provider_refused;
  if (named(kRepeatable)) return core::provider_errc::upstream_busy;
  return core::provider_errc{};
}

class WorkBuddyRouteAdapter final : public products::RouteAdapter {
 public:
  std::unique_ptr<products::ModelLister> MakeListing() const override {
    return products::MakeWorkBuddyLister(ListingHeaders());
  }

  std::vector<std::string> ListingHeaders() const override {
    return ::pu::products::ListingHeaders();
  }

  core::RequestStyle MakeRequestStyle(std::string_view conversation_id) const override {
    core::RequestStyle style;
    for (const std::string_view line : kRequestHeaders) style.static_headers.emplace_back(line);
    style.turn_headers = &TurnHeaders;
    style.conversation_id = std::string(conversation_id);
    return style;
  }

  std::vector<products::ReasoningEffort> FallbackEfforts() const override {
    std::vector<products::ReasoningEffort> efforts;
    efforts.reserve(WorkBuddyEffortDialect().labels.size());
    for (const auto& [effort, word] : WorkBuddyEffortDialect().labels) {
      (void)word;
      efforts.push_back(effort);
    }
    return efforts;
  }

  products::NativeReasoning ResolveReasoning(
      const products::ReasoningOptions& requested,
      const products::ModelProfile& profile) const override {
    return products::ResolveReasoning(WorkBuddyEffortDialect(), requested, profile.reasoning);
  }

  void AdaptWireRequest(boost::json::value& body) const override {
    NormalizeWorkBuddyRequest(body);
  }

  core::provider_errc ClassifyError(std::string_view native_code) const override {
    return BusinessKind(native_code);
  }

  // Product billing hook: returns the provider-reported cost, or nullopt.
  std::optional<pu::Cost> CalculateCost(const pu::TokenUsage& usage) const override {
    if (usage.cost) return usage.cost;
    return std::nullopt;
  }
};

std::shared_ptr<products::RouteAdapter> MakeWorkBuddyRoute() {
  return std::make_shared<WorkBuddyRouteAdapter>();
}

const std::array<products::RouteSpec, 1> kRoutes = {{
    {
        .protocol = products::Protocol::kChatCompletions,
        .default_address = "https://www.workbuddy.cn/v2",
        .make_adapter = &MakeWorkBuddyRoute,
        .transcription_path = {},
        .key_requirement = products::KeyRequirement::kRequired,
        .reasoning_control = products::ReasoningControl::kEffort,
        .reasoning_echo = products::kEchoToolCallsWithEmptyFallback,
        .server_state = std::nullopt,
        .auth = std::nullopt,
    },
}};

}  // namespace

std::span<const products::Product> WorkBuddyRows() {
  static const products::Product product = [] {
    products::Product p = MakeProduct(
        products::ProductId::kWorkBuddy, "workbuddy", "TENCENT_API_KEY", kRoutes,
        /*prefixes_agent_name=*/true);
    p.billing = {products::BillingKind::kReported, "credit", "credits"};
    return p;
  }();
  return {&product, 1};
}

}  // namespace pu::products

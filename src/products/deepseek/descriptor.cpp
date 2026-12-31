// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include "products/catalogue.hpp"

#include <array>
#include <string>
#include <string_view>

namespace pu::products {
namespace {

constexpr std::string_view kAnthropicPrefix = "/anthropic/v1";

// The Anthropic-compatible messages endpoint lives under /anthropic/v1, while
// the catalogue stays at /v1/models with Bearer auth.
std::unique_ptr<products::ModelLister> MakeDeepSeekMessagesLister(
    products::ReasoningDialect dialect) {
  return std::make_unique<ShapeModelLister>(ShapeModelLister::Options{
      .shape = CompatibleCatalogShape(),
      .dialect = std::move(dialect),
      .url = [](const std::string& address) {
        std::string origin = address;
        if (origin.ends_with(kAnthropicPrefix)) {
          origin.resize(origin.size() - kAnthropicPrefix.size());
        }
        return origin + "/v1/models";
      },
      .headers = {},
      .auth = core::BearerAuth(),
      .parser = {},
  });
}

class DeepSeekRouteAdapter : public products::RouteAdapter {
 public:
  std::unique_ptr<products::ModelLister> MakeListing() const override {
    return MakeOpenAICompatibleLister(products::NoneEffortDialect(true));
  }

  products::NativeReasoning ResolveReasoning(
      const products::ReasoningOptions& requested,
      const products::ModelProfile& profile) const override {
    return products::ResolveReasoning(products::NoneEffortDialect(true), requested, profile.reasoning);
  }

  std::vector<products::ReasoningEffort> FallbackEfforts() const override {
    return products::ReasoningEfforts();
  }

  // Product billing hook: returns the provider-reported cost, or nullopt.
  std::optional<pu::Cost> CalculateCost(const pu::TokenUsage& usage) const override {
    if (usage.cost) return usage.cost;
    return std::nullopt;
  }
};

class DeepSeekMessagesRouteAdapter final : public DeepSeekRouteAdapter {
 public:
  std::unique_ptr<products::ModelLister> MakeListing() const override {
    return MakeDeepSeekMessagesLister(BudgetDialect());
  }

  std::vector<products::ReasoningEffort> FallbackEfforts() const override {
    return {};
  }

  products::NativeReasoning ResolveReasoning(
      const products::ReasoningOptions& requested,
      const products::ModelProfile& profile) const override {
    return products::ResolveReasoning(BudgetDialect(), requested, profile.reasoning);
  }
};

std::shared_ptr<products::RouteAdapter> MakeDeepSeekRoute() {
  return std::make_shared<DeepSeekRouteAdapter>();
}

std::shared_ptr<products::RouteAdapter> MakeDeepSeekMessagesRoute() {
  return std::make_shared<DeepSeekMessagesRouteAdapter>();
}

const std::array<products::RouteSpec, 3> kRoutes = {{
    EchoingRoute(products::Protocol::kChatCompletions, "https://api.deepseek.com/v1",
                 &MakeDeepSeekRoute, products::ReasoningControl::kEffort,
                 products::kEchoToolCallsWithEmptyFallback),
    {
        .protocol = products::Protocol::kResponses,
        .default_address = "https://api.deepseek.com/v1",
        .make_adapter = &MakeDeepSeekRoute,
        .transcription_path = {},
        .key_requirement = products::KeyRequirement::kRequired,
        .reasoning_control = products::ReasoningControl::kEffort,
        .server_state = false,
        .auth = std::nullopt,
    },
    {
        .protocol = products::Protocol::kMessages,
        .default_address = "https://api.deepseek.com/anthropic/v1",
        .make_adapter = &MakeDeepSeekMessagesRoute,
        .transcription_path = {},
        .key_requirement = products::KeyRequirement::kRequired,
        .reasoning_control = products::ReasoningControl::kBudget,
        .server_state = std::nullopt,
        .auth = std::nullopt,
    },
}};

}  // namespace

std::span<const products::Product> DeepSeekRows() {
  static const products::Product product = MakeProduct(
      products::ProductId::kDeepSeek, "deepseek", "DEEPSEEK_API_KEY", kRoutes);
  return {&product, 1};
}

}  // namespace pu::products

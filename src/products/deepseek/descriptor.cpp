// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include <array>

namespace pu::products {
namespace {

class DeepSeekRouteAdapter final : public products::RouteAdapter {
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

std::shared_ptr<products::RouteAdapter> MakeDeepSeekRoute() {
  return std::make_shared<DeepSeekRouteAdapter>();
}

const std::array<products::RouteSpec, 1> kRoutes = {{
    ListedRoute(products::Protocol::kChatCompletions, "https://api.deepseek.com/v1",
                &MakeDeepSeekRoute, products::ReasoningControl::kEffort),
}};

}  // namespace

std::span<const products::Product> DeepSeekRows() {
  static const products::Product product = MakeProduct(
      products::ProductId::kDeepSeek, "deepseek", "DEEPSEEK_API_KEY", kRoutes);
  return {&product, 1};
}

}  // namespace pu::products

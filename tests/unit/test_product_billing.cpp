// SPDX-License-Identifier: GPL-3.0-only


#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <optional>
#include <string>

#include "pu/core/tool_types.hpp"
#include "pu/products/product.hpp"
#include "pu/products/route_adapter.hpp"
#include "products/support.hpp"

namespace {

pu::TokenUsage UsageWithCost(double amount, std::string_view unit) {
  pu::TokenUsage usage;
  usage.prompt_tokens = 100;
  usage.completion_tokens = 50;
  usage.cost = pu::Cost{amount, std::string(unit)};
  return usage;
}

pu::TokenUsage UsageWithoutCost() {
  pu::TokenUsage usage;
  usage.prompt_tokens = 100;
  usage.completion_tokens = 50;
  return usage;
}

}  // namespace

TEST_CASE("Default RouteAdapter reports no cost", "[products][billing]") {
  struct DefaultAdapter final : public pu::products::RouteAdapter {
    std::unique_ptr<pu::products::ModelLister> MakeListing() const override { return {}; }
    pu::products::NativeReasoning ResolveReasoning(
        const pu::products::ReasoningOptions&,
        const pu::products::ModelProfile&) const override {
      return {};
    }
  };

  DefaultAdapter adapter;
  REQUIRE_FALSE(adapter.CalculateCost(UsageWithCost(0.05, "usd")).has_value());
  REQUIRE_FALSE(adapter.CalculateCost(UsageWithoutCost()).has_value());
}

TEST_CASE("StandardRouteAdapter returns provider-reported cost", "[products][billing]") {
  pu::products::StandardRouteAdapter adapter(
      [](pu::products::ReasoningDialect) {
        return std::unique_ptr<pu::products::ModelLister>{};
      },
      pu::products::NoneEffortDialect(true));

  REQUIRE(adapter.CalculateCost(UsageWithCost(0.05, "usd"))->amount == 0.05);
  REQUIRE(adapter.CalculateCost(UsageWithCost(0.05, "usd"))->unit == "usd");
  REQUIRE_FALSE(adapter.CalculateCost(UsageWithoutCost()).has_value());
}

TEST_CASE("WorkBuddy adapter returns provider-reported cost", "[products][billing]") {
  auto adapter = pu::products::RouteAdapterFor(
      pu::products::ProductId::kWorkBuddy, pu::products::Protocol::kChatCompletions);
  REQUIRE(adapter != nullptr);

  REQUIRE(adapter->CalculateCost(UsageWithCost(10.0, "credits"))->amount == 10.0);
  REQUIRE(adapter->CalculateCost(UsageWithCost(10.0, "credits"))->unit == "credits");
  REQUIRE_FALSE(adapter->CalculateCost(UsageWithoutCost()).has_value());
}

TEST_CASE("DeepSeek adapter returns provider-reported cost", "[products][billing]") {
  auto adapter = pu::products::RouteAdapterFor(
      pu::products::ProductId::kDeepSeek, pu::products::Protocol::kChatCompletions);
  REQUIRE(adapter != nullptr);

  REQUIRE(adapter->CalculateCost(UsageWithCost(0.14, "usd"))->amount == 0.14);
  REQUIRE(adapter->CalculateCost(UsageWithCost(0.14, "usd"))->unit == "usd");
  REQUIRE_FALSE(adapter->CalculateCost(UsageWithoutCost()).has_value());
}

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/products/route_adapter.hpp"
#include "pu/products/product.hpp"

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace pu::products {

using ModelListerFactory = std::unique_ptr<products::ModelLister> (*)(products::ReasoningDialect);


inline products::ReasoningDialect WorkBuddyEffortDialect() {
  products::ReasoningDialect dialect;
  dialect.control = products::ReasoningControl::kEffort;
  dialect.labels = {
      {products::ReasoningEffort::kOff, "off"},
      {products::ReasoningEffort::kMinimal, "minimal"},
      {products::ReasoningEffort::kLow, "low"},
      {products::ReasoningEffort::kMedium, "medium"},
      {products::ReasoningEffort::kHigh, "high"},
      {products::ReasoningEffort::kXHigh, "xhigh"},
      {products::ReasoningEffort::kMax, "max"},
  };
  return dialect;
}

inline products::ReasoningDialect BudgetDialect() {
  products::ReasoningDialect dialect;
  dialect.control = products::ReasoningControl::kBudget;
  return dialect;
}

std::unique_ptr<products::ModelLister> MakeOpenAICompatibleLister(products::ReasoningDialect d);
std::unique_ptr<products::ModelLister> MakeOllamaNativeLister(products::ReasoningDialect d);
std::unique_ptr<products::ModelLister> MakeMessagesLister(products::ReasoningDialect d);
std::unique_ptr<products::ModelLister> MakeNimLister(products::ReasoningDialect d);
std::unique_ptr<products::ModelLister> MakeNimMessagesLister(products::ReasoningDialect d);

class StandardRouteAdapter : public products::RouteAdapter {
 public:
  StandardRouteAdapter(ModelListerFactory make_listing, products::ReasoningDialect dialect)
      : make_listing_(make_listing), dialect_(std::move(dialect)) {}

  std::unique_ptr<products::ModelLister> MakeListing() const override {
    if (make_listing_) return make_listing_(dialect_);
    return {};
  }

  std::vector<products::ReasoningEffort> FallbackEfforts() const override {
    std::vector<products::ReasoningEffort> efforts;
    efforts.reserve(dialect_.labels.size());
    for (const auto& [effort, word] : dialect_.labels) {
      (void)word;
      efforts.push_back(effort);
    }
    return efforts;
  }

  products::NativeReasoning ResolveReasoning(
      const products::ReasoningOptions& requested,
      const products::ModelProfile& profile) const override {
    return products::ResolveReasoning(dialect_, requested, profile.reasoning);
  }

  // Product billing hook: returns the provider-reported cost, or nullopt.
  std::optional<pu::Cost> CalculateCost(const pu::TokenUsage& usage) const override {
    if (usage.cost) return usage.cost;
    return std::nullopt;
  }

 private:
  ModelListerFactory make_listing_;
  products::ReasoningDialect dialect_;
};

inline std::shared_ptr<products::RouteAdapter> MakeOpenAiRoute() {
  return std::make_shared<StandardRouteAdapter>(&MakeOpenAICompatibleLister,
                                                products::NoneEffortDialect(true));
}

std::shared_ptr<products::RouteAdapter> MakeNimRoute();

inline std::shared_ptr<products::RouteAdapter> MakeLlamaCppRoute() {
  return std::make_shared<StandardRouteAdapter>(&MakeOpenAICompatibleLister,
                                                products::NoneEffortDialect(true));
}

inline std::shared_ptr<products::RouteAdapter> MakeOllamaNativeRoute() {
  return std::make_shared<StandardRouteAdapter>(&MakeOllamaNativeLister,
                                                products::NoneEffortDialect(true));
}

inline std::shared_ptr<products::RouteAdapter> MakeOllamaCloudRoute() {
  return std::make_shared<StandardRouteAdapter>(&MakeOpenAICompatibleLister,
                                                products::NoneEffortDialect(true));
}

inline std::shared_ptr<products::RouteAdapter> MakeAnthropicRoute() {
  return std::make_shared<StandardRouteAdapter>(&MakeMessagesLister, BudgetDialect());
}

inline products::RouteSpec ListedRoute(products::Protocol protocol,
                                    std::string_view default_address,
                                    products::RouteAdapterFactory make_adapter,
                                    products::ReasoningControl reasoning_control,
                                    products::KeyRequirement key_requirement =
                                        products::KeyRequirement::kRequired) {
  return products::RouteSpec{
      .protocol = protocol,
      .default_address = default_address,
      .make_adapter = make_adapter,
      .transcription_path = {},
      .key_requirement = key_requirement,
      .reasoning_control = reasoning_control,
      .server_state = std::nullopt,
      .auth = std::nullopt,
  };
}

inline products::RouteSpec EchoingRoute(products::Protocol protocol,
                                        std::string_view default_address,
                                        products::RouteAdapterFactory make_adapter,
                                        products::ReasoningControl reasoning_control,
                                        products::ReasoningEchoSpec reasoning_echo,
                                        products::KeyRequirement key_requirement =
                                            products::KeyRequirement::kRequired) {
  products::RouteSpec route =
      ListedRoute(protocol, default_address, make_adapter, reasoning_control, key_requirement);
  route.reasoning_echo = reasoning_echo;
  return route;
}

inline products::Product MakeProduct(
    products::ProductId id,
    std::string_view name,
    std::string_view api_key_env,
    std::span<const products::RouteSpec> routes,
    bool prefixes_agent_name = false) {
  return products::Product{
      .id = id,
      .name = name,
      .api_key_env = api_key_env,
      .prefixes_agent_name = prefixes_agent_name,
      .routes = routes,
  };
}

std::span<const products::Product> RegisteredRows();
std::span<const products::Product> OllamaRows();
std::span<const products::Product> OpenAIRows();
std::span<const products::Product> DeepSeekRows();
std::span<const products::Product> NimRows();
std::span<const products::Product> WorkBuddyRows();
std::span<const products::Product> LlamaCppRows();
std::span<const products::Product> AnthropicRows();

}  // namespace pu::products

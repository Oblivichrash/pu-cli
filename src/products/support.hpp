// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/llm/route_adapter.hpp"
#include "pu/model/product.hpp"

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace pu::products {

enum class CatalogueKind {
  kOpenAICompatible,
  kOllamaNative,
  kMessages,
};


inline model::ReasoningDialect WorkBuddyEffortDialect() {
  model::ReasoningDialect dialect;
  dialect.control = model::ReasoningControl::kEffort;
  dialect.labels = {
      {model::ReasoningEffort::kOff, "off"},
      {model::ReasoningEffort::kMinimal, "minimal"},
      {model::ReasoningEffort::kLow, "low"},
      {model::ReasoningEffort::kMedium, "medium"},
      {model::ReasoningEffort::kHigh, "high"},
      {model::ReasoningEffort::kXHigh, "xhigh"},
      {model::ReasoningEffort::kMax, "max"},
  };
  return dialect;
}

inline model::ReasoningDialect BudgetDialect() {
  model::ReasoningDialect dialect;
  dialect.control = model::ReasoningControl::kBudget;
  return dialect;
}

class StandardRouteAdapter final : public llm::RouteAdapter {
 public:
  StandardRouteAdapter(CatalogueKind catalogue, model::ReasoningDialect dialect)
      : catalogue_(catalogue), dialect_(std::move(dialect)) {}

  std::unique_ptr<llm::ModelLister> MakeListing() const override {
    switch (catalogue_) {
      case CatalogueKind::kOpenAICompatible:
        return std::make_unique<llm::OpenAICompatibleModelLister>(dialect_);
      case CatalogueKind::kOllamaNative:
        return std::make_unique<llm::OllamaNativeModelLister>(dialect_);
      case CatalogueKind::kMessages:
        return std::make_unique<llm::MessagesModelLister>(dialect_);
    }
    return {};
  }

  std::vector<model::ReasoningEffort> FallbackEfforts() const override {
    std::vector<model::ReasoningEffort> efforts;
    efforts.reserve(dialect_.labels.size());
    for (const auto& [effort, word] : dialect_.labels) {
      (void)word;
      efforts.push_back(effort);
    }
    return efforts;
  }

  model::NativeReasoning ResolveReasoning(
      const model::ReasoningOptions& requested,
      const model::ModelProfile& profile) const override {
    return model::ResolveReasoning(dialect_, requested, profile.reasoning);
  }

 private:
  CatalogueKind catalogue_;
  model::ReasoningDialect dialect_;
};

inline std::shared_ptr<llm::RouteAdapter> MakeOpenAiRoute() {
  return std::make_shared<StandardRouteAdapter>(CatalogueKind::kOpenAICompatible,
                                                model::NoneEffortDialect(true));
}

inline std::shared_ptr<llm::RouteAdapter> MakeDeepSeekRoute() {
  return std::make_shared<StandardRouteAdapter>(CatalogueKind::kOpenAICompatible,
                                                model::NoneEffortDialect(true));
}

inline std::shared_ptr<llm::RouteAdapter> MakeNimRoute() {
  return std::make_shared<StandardRouteAdapter>(CatalogueKind::kOpenAICompatible,
                                                model::NoneEffortDialect(false));
}

inline std::shared_ptr<llm::RouteAdapter> MakeLlamaCppRoute() {
  return std::make_shared<StandardRouteAdapter>(CatalogueKind::kOpenAICompatible,
                                                model::NoneEffortDialect(true));
}

inline std::shared_ptr<llm::RouteAdapter> MakeOllamaNativeRoute() {
  return std::make_shared<StandardRouteAdapter>(CatalogueKind::kOllamaNative,
                                                model::NoneEffortDialect(true));
}

inline std::shared_ptr<llm::RouteAdapter> MakeOllamaCloudRoute() {
  return std::make_shared<StandardRouteAdapter>(CatalogueKind::kOpenAICompatible,
                                                model::NoneEffortDialect(true));
}

inline std::shared_ptr<llm::RouteAdapter> MakeAnthropicRoute() {
  return std::make_shared<StandardRouteAdapter>(CatalogueKind::kMessages, BudgetDialect());
}

inline model::RouteSpec ListedRoute(model::Protocol protocol,
                                    std::string_view default_address,
                                    model::RouteAdapterFactory make_adapter,
                                    model::ReasoningControl reasoning_control,
                                    model::KeyRequirement key_requirement =
                                        model::KeyRequirement::kRequired) {
  return model::RouteSpec{
      .protocol = protocol,
      .default_address = default_address,
      .make_adapter = make_adapter,
      .transcription_path = {},
      .key_requirement = key_requirement,
      .reasoning_control = reasoning_control,
  };
}

std::span<const model::Product> RegisteredRows();
std::span<const model::Product> OllamaRows();
std::span<const model::Product> OpenAIRows();
std::span<const model::Product> DeepSeekRows();
std::span<const model::Product> NimRows();
std::span<const model::Product> WorkBuddyRows();
std::span<const model::Product> LlamaCppRows();
std::span<const model::Product> AnthropicRows();

}  // namespace pu::products

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <boost/json.hpp>

#include "pu/products/product.hpp"
#include "pu/products/model_listing.hpp"


namespace pu::products {

struct ModelBinding {
  ProductId product = ProductId::kOllama;
  Protocol protocol = Protocol::kChatCompletions;
  std::string address;
  std::string model;
  // The product's key, resolved from the product's own variable when the
  // endpoint is built. A product change resolves it again.
  std::optional<std::string> api_key;
  float temperature = 0.7f;
  std::optional<std::string> system_prompt;
  std::optional<int> max_tokens;
  ReasoningOptions reasoning;
  std::optional<float> top_p;
  std::optional<float> frequency_penalty;
  std::optional<float> presence_penalty;
  std::optional<int> seed;
  std::optional<int> top_k;
  std::vector<std::string> stop;
  std::optional<boost::json::value> response_schema;
  std::optional<int> context_window;
  std::optional<std::string> transcription_address;
  std::string transcription_path;
  std::optional<std::string> transcription_model;
  std::optional<std::string> transcription_api_key;
  std::optional<std::string> speech_address;
  std::optional<std::string> speech_voice;

  std::string TranscriptionHost() const {
    return transcription_address.has_value() ? *transcription_address : address;
  }

  std::string SpeechHost() const {
    return speech_address.has_value() ? *speech_address : address;
  }

  const RouteSpec& Route() const { return RouteSpecFor(product, protocol); }
  Protocol ProtocolId() const { return protocol; }
};

void ReadModelBindingFields(ModelBinding& cfg, const boost::json::value& j);
ModelBinding ReadModelBinding(const boost::json::value& j);
const Product& ProductForConfig(const ModelBinding& cfg);

inline void tag_invoke(boost::json::value_from_tag, boost::json::value& j,
                       const ModelBinding& cfg) {
  j = {
      {"product", ProductName(cfg.product)},
      {"address", cfg.address},
      {"model", cfg.model},
      {"temperature", cfg.temperature},
  };
  j.as_object()["protocol"] = ProtocolName(cfg.protocol);
  if (cfg.reasoning.effort) {
    j.as_object()["reasoning_effort"] = std::string(ReasoningEffortName(*cfg.reasoning.effort));
  }
  if (cfg.reasoning.budget_tokens) {
    j.as_object()["reasoning_budget"] = *cfg.reasoning.budget_tokens;
  }
  if (cfg.max_tokens) j.as_object()["max_tokens"] = *cfg.max_tokens;
  if (cfg.top_p) j.as_object()["top_p"] = *cfg.top_p;
  if (cfg.frequency_penalty) j.as_object()["frequency_penalty"] = *cfg.frequency_penalty;
  if (cfg.presence_penalty) j.as_object()["presence_penalty"] = *cfg.presence_penalty;
  if (cfg.seed) j.as_object()["seed"] = *cfg.seed;
  if (cfg.top_k) j.as_object()["top_k"] = *cfg.top_k;
  if (!cfg.stop.empty()) j.as_object()["stop"] = boost::json::value_from(cfg.stop);
  if (cfg.response_schema) j.as_object()["response_schema"] = *cfg.response_schema;
  if (cfg.context_window) j.as_object()["context_window"] = *cfg.context_window;
}

inline ModelBinding tag_invoke(boost::json::value_to_tag<ModelBinding>,
                                const boost::json::value& j) {
  return ReadModelBinding(j);
}

ModelBinding ModelBindingForProduct(std::string_view product);

}  // namespace pu::products

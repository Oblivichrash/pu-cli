// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <boost/json.hpp>

#include "pu/model/product.hpp"
#include "pu/model/listing.hpp"


namespace pu::model {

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
  // The values of the keys this route names beyond the ones above, held as the
  // file wrote them. A route that does not name a key cannot carry it.
  std::map<std::string, boost::json::value> route_values;
  std::optional<float> top_p;
  std::optional<int> seed;
  std::vector<std::string> stop;
  std::optional<boost::json::value> response_schema;
  std::optional<int> context_window;
  std::optional<std::string> transcription_address;
  std::string transcription_path;
  std::optional<std::string> transcription_model;
  std::optional<std::string> transcription_api_key;
  std::optional<std::string> speech_address;
  std::optional<std::string> speech_voice;

  std::string Thinking() const {
    const std::string level = RouteValue("thinking");
    return level.empty() ? "auto" : level;
  }
  int ThinkingBudget() const { return RouteInt("thinking_budget"); }

  std::string RouteValue(std::string_view key) const {
    const auto it = route_values.find(std::string(key));
    if (it == route_values.end() || !it->second.is_string()) return "";
    return boost::json::value_to<std::string>(it->second);
  }

  int RouteInt(std::string_view key) const {
    const auto it = route_values.find(std::string(key));
    if (it == route_values.end() || !it->second.is_int64()) return 0;
    return static_cast<int>(it->second.as_int64());
  }

  std::string TranscriptionHost() const {
    return transcription_address.has_value() ? *transcription_address : address;
  }

  std::string SpeechHost() const {
    return speech_address.has_value() ? *speech_address : address;
  }

  const RouteSpec& Route() const { return EffectiveRoute(product, protocol); }
  Protocol ProtocolId() const { return protocol; }
};

inline std::string RouteKeyList(const ModelBinding& cfg) {
  std::string names;
  for (const std::string_view named : cfg.Route().keys) {
    if (!names.empty()) names += ", ";
    names += std::string(named);
  }
  return names.empty() ? std::string("no thinking key") : names;
}

inline bool RouteNamesKey(const ModelBinding& cfg, std::string_view key) {
  for (const std::string_view named : cfg.Route().keys) {
    if (named == key) return true;
  }
  return false;
}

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
  if (RouteNamesKey(cfg, "thinking")) j.as_object()["thinking"] = cfg.Thinking();
  for (const auto& [key, value] : cfg.route_values) {
    if (key == "thinking") continue;
    j.as_object()[key] = value;
  }
  if (cfg.max_tokens) j.as_object()["max_tokens"] = *cfg.max_tokens;
  if (cfg.top_p) j.as_object()["top_p"] = *cfg.top_p;
  if (cfg.seed) j.as_object()["seed"] = *cfg.seed;
  if (!cfg.stop.empty()) j.as_object()["stop"] = boost::json::value_from(cfg.stop);
  if (cfg.response_schema) j.as_object()["response_schema"] = *cfg.response_schema;
  if (cfg.context_window) j.as_object()["context_window"] = *cfg.context_window;
}

inline ModelBinding tag_invoke(boost::json::value_to_tag<ModelBinding>,
                                const boost::json::value& j) {
  return ReadModelBinding(j);
}

ModelBinding ModelBindingForProduct(std::string_view product);

}  // namespace pu::model

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/json.hpp>

#include "pu/llm/llm_types.hpp"
#include "pu/model/vendor.hpp"
#include "pu/core/http_client.hpp"
#include "pu/core/json.hpp"
#include "pu/model/listing.hpp"


namespace pu::model {

struct Endpoint {
  VendorId vendor = VendorId::kOllama;
  Protocol protocol = Protocol::kChatCompletions;
  std::string address;
  std::string model;
  std::optional<std::string> api_key;
  float temperature = 0.7f;
  std::optional<std::string> system_prompt;
  std::optional<int> max_tokens;
  ThinkingLevel thinking = ThinkingLevel::kServerDefault;
  std::optional<float> top_p;
  std::optional<int> seed;
  std::vector<std::string> stop;
  std::optional<boost::json::value> response_schema;
  std::optional<int> context_window;
  std::optional<std::string> transcription_address;
  std::string transcription_path;
  std::optional<std::string> transcription_model;
  std::optional<std::string> transcription_api_key;

  std::string TranscriptionHost() const {
    return transcription_address.has_value() ? *transcription_address : address;
  }

  const RouteSpec& Route() const { return EffectiveRoute(vendor, protocol); }
  Protocol ProtocolId() const { return protocol; }
};

inline VendorId ReadVendor(const boost::json::value& j) {
  const std::string name = json::ValueOrDefault<std::string>(j, "vendor", "");
  if (name.empty()) throw GenericError("Missing vendor in endpoint: name one of " + VendorNames());
  const std::optional<VendorId> parsed = ParseVendorId(name);
  if (!parsed) throw GenericError("Unknown vendor: " + name);
  return *parsed;
}

inline Protocol ReadProtocol(const boost::json::value& j) {
  const std::string name = json::ValueOrDefault<std::string>(j, "protocol", "");
  if (name.empty()) {
    throw GenericError("Missing protocol in endpoint; name one of " +
                       std::string(ProtocolNamesList()));
  }
  const std::optional<Protocol> parsed = ParseProtocol(name);
  if (!parsed) {
    throw GenericError("Unknown protocol: " + name + "; name one of " +
                       std::string(ProtocolNamesList()));
  }
  return *parsed;
}

inline void ReadEndpointFields(Endpoint& cfg, const boost::json::value& j) {
  cfg.vendor = ReadVendor(j);
  cfg.protocol = ReadProtocol(j);
  cfg.address = json::ValueOrDefault<std::string>(j, "address", "");
  cfg.model = json::ValueOrDefault<std::string>(j, "model", "");
  if (json::HasKey(j, "api_key") && j.at("api_key").is_string()) {
    std::string key = boost::json::value_to<std::string>(j.at("api_key"));
    cfg.api_key = key.empty() ? std::optional<std::string>{} : std::move(key);
  }
  cfg.temperature = json::ValueOrDefault<float>(j, "temperature", 0.7f);
  cfg.max_tokens = json::OptionalOrDefault<int>(j, "max_tokens");
  cfg.top_p = json::OptionalOrDefault<float>(j, "top_p");
  cfg.seed = json::OptionalOrDefault<int>(j, "seed");
  cfg.stop = json::StringArrayOrEmpty(j, "stop");
  if (json::HasKey(j, "response_schema")) cfg.response_schema = j.at("response_schema");
  cfg.context_window = json::OptionalOrDefault<int>(j, "context_window");
  cfg.transcription_address = json::OptionalOrDefault<std::string>(j, "transcription_address");
  cfg.transcription_path = json::ValueOrDefault<std::string>(j, "transcription_path", "");
  cfg.transcription_model = json::OptionalOrDefault<std::string>(j, "transcription_model");
  cfg.transcription_api_key = json::OptionalOrDefault<std::string>(j, "transcription_api_key");
  cfg.thinking = ReadThinkingLevel(j);
}

inline Endpoint ReadEndpoint(const boost::json::value& j) {
  Endpoint cfg;
  ReadEndpointFields(cfg, j);
  return cfg;
}

inline void tag_invoke(boost::json::value_from_tag, boost::json::value& j,
                       const Endpoint& cfg) {
  j = {
      {"vendor", VendorName(cfg.vendor)},
      {"address", cfg.address},
      {"model", cfg.model},
      {"api_key", cfg.api_key.value_or("")},
      {"temperature", cfg.temperature},
      {"thinking", ThinkingLevelName(cfg.thinking)},
  };
  j.as_object()["protocol"] = ProtocolName(cfg.protocol);
  if (cfg.max_tokens) j.as_object()["max_tokens"] = *cfg.max_tokens;
  if (cfg.top_p) j.as_object()["top_p"] = *cfg.top_p;
  if (cfg.seed) j.as_object()["seed"] = *cfg.seed;
  if (!cfg.stop.empty()) j.as_object()["stop"] = boost::json::value_from(cfg.stop);
  if (cfg.response_schema) j.as_object()["response_schema"] = *cfg.response_schema;
  if (cfg.context_window) j.as_object()["context_window"] = *cfg.context_window;
}

inline Endpoint tag_invoke(boost::json::value_to_tag<Endpoint>,
                                const boost::json::value& j) {
  return ReadEndpoint(j);
}

inline const Vendor& VendorForConfig(const Endpoint& cfg) {
  if (cfg.address.empty()) {
    throw GenericError("Missing address for vendor: " + std::string(VendorName(cfg.vendor)));
  }
  return VendorForId(cfg.vendor);
}

Endpoint EndpointForVendor(std::string_view vendor);

}  // namespace pu::model

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/config/error.hpp"
#include <system_error>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/json.hpp>

#include "pu/model/vendor.hpp"

#include "pu/core/json.hpp"
#include "pu/model/listing.hpp"


namespace pu::model {

struct Endpoint {
  VendorId vendor = VendorId::kOllama;
  Protocol protocol = Protocol::kChatCompletions;
  std::string address;
  std::string model;
  // The vendor's key, resolved from the vendor's own variable when the
  // endpoint is built. A vendor change resolves it again.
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

  const RouteSpec& Route() const { return EffectiveRoute(vendor, protocol); }
  Protocol ProtocolId() const { return protocol; }
};

inline VendorId ReadVendor(const boost::json::value& j) {
  const std::string name = json::ValueOrDefault<std::string>(j, "vendor", "");
  if (name.empty()) throw std::system_error{config::errc::invalid_config, "Missing vendor in endpoint: name one of " + VendorNames()};
  const std::optional<VendorId> parsed = ParseVendorId(name);
  if (!parsed) throw std::system_error{config::errc::invalid_config, "Unknown vendor: " + name};
  return *parsed;
}

inline Protocol ReadProtocol(const boost::json::value& j) {
  const std::string name = json::ValueOrDefault<std::string>(j, "protocol", "");
  if (name.empty()) {
    throw std::system_error{config::errc::invalid_config, "Missing protocol in endpoint; name one of " +
                       std::string(ProtocolNamesList())};
  }
  const std::optional<Protocol> parsed = ParseProtocol(name);
  if (!parsed) {
    throw std::system_error{config::errc::invalid_config, "Unknown protocol: " + name + "; name one of " +
                       std::string(ProtocolNamesList())};
  }
  return *parsed;
}

inline std::string RouteKeyList(const Endpoint& cfg) {
  std::string names;
  for (const std::string_view named : cfg.Route().keys) {
    if (!names.empty()) names += ", ";
    names += std::string(named);
  }
  return names.empty() ? std::string("no thinking key") : names;
}

inline bool RouteNamesKey(const Endpoint& cfg, std::string_view key) {
  for (const std::string_view named : cfg.Route().keys) {
    if (named == key) return true;
  }
  return false;
}

inline void ReadRouteValues(Endpoint& cfg, const boost::json::value& j) {
  for (const std::string_view key : cfg.Route().keys) {
    if (!json::HasKey(j, key)) continue;
    cfg.route_values[std::string(key)] = j.at(key);
  }
  for (const auto& [key, value] : j.as_object()) {
    if (key == "vendor" || key == "protocol" || key == "address" || key == "model" ||
        key == "temperature" || key == "max_tokens" || key == "top_p" ||
        key == "seed" || key == "stop" || key == "response_schema" ||
        key == "context_window" || key == "system_prompt" ||
        key.rfind("transcription_", 0) == 0) {
      continue;
    }
    if (RouteNamesKey(cfg, key)) continue;
    throw std::system_error{config::errc::invalid_config, "'endpoint." + std::string(key) + "' does not belong to " +
                       std::string(VendorName(cfg.vendor)) + " " +
                       std::string(ProtocolName(cfg.protocol)) + "; it carries " +
                       RouteKeyList(cfg)};
  }
}

inline void ReadEndpointFields(Endpoint& cfg, const boost::json::value& j) {
  cfg.vendor = ReadVendor(j);
  cfg.protocol = ReadProtocol(j);
  cfg.address = json::ValueOrDefault<std::string>(j, "address", "");
  cfg.model = json::ValueOrDefault<std::string>(j, "model", "");
  if (json::HasKey(j, "api_key")) {
    throw std::system_error{config::errc::invalid_config, "'endpoint.api_key' is not read: the key is the vendor's own variable, " +
                       std::string(ApiKeyEnvFor(cfg.vendor))};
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
  ReadRouteValues(cfg, j);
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

inline Endpoint tag_invoke(boost::json::value_to_tag<Endpoint>,
                                const boost::json::value& j) {
  return ReadEndpoint(j);
}

inline const Vendor& VendorForConfig(const Endpoint& cfg) {
  if (cfg.address.empty()) {
    throw std::system_error{config::errc::invalid_config, "Missing address for vendor: " + std::string(VendorName(cfg.vendor))};
  }
  return VendorForId(cfg.vendor);
}

Endpoint EndpointForVendor(std::string_view vendor);

}  // namespace pu::model

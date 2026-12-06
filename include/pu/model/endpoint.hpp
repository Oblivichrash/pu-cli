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
  // Empty until a vendor's own address fills it. ReadEndpointFields does, and so does every caller
  // that builds an endpoint from a name.
  std::string address;
  std::string model;
  std::optional<std::string> api_key;
  float temperature = 0.7f;
  std::optional<std::string> system_prompt;
  // Absent means "send no cap", which is not the same as any number.
  std::optional<int> max_tokens;
  ThinkingLevel thinking = ThinkingLevel::kServerDefault;
  // Absent means "send none", leaving the provider's own default in place rather than pinning
  // 1.0: a product whose default is not 1.0 would otherwise be silently narrowed.
  std::optional<float> top_p;
  // For repeatable turns, where a provider honours it. Absent for the same reason as `top_p`.
  std::optional<int> seed;
  // Sent as the protocol's `stop`. Empty means none, which does not override a provider's default.
  std::vector<std::string> stop;
  // Sent as the protocol's `response_format`. Present, a vendor that honours it either answers
  // conforming JSON or refuses the turn -- and a refused turn is better than a malformed tool
  // argument discovered two layers up.
  std::optional<boost::json::value> response_schema;
  // Advisory: nothing trims against it, because a vendor that truncates silently would turn a
  // wrong number into a bug nobody could see. Named, it outranks the product's catalogue.
  std::optional<int> context_window;
  // An audio server that is not the chat one. Absent means the chat address at the route's own
  // path, which is what a `llamacpp` endpoint wants and no cloud row offers. Naming an address here
  // makes the path read from the endpoint: an OpenAI-compatible transcription server is
  // `/v1/audio/transcriptions`, and no chat product's row says so.
  std::optional<std::string> transcription_address;
  std::string transcription_path;
  // A chat model and a speech-to-text model are different weights. Absent means `model`.
  std::optional<std::string> transcription_model;
  // Absent means `api_key`.
  std::optional<std::string> transcription_api_key;

  // The address `Transcribe` dials: the dedicated one when named, else the chat address.
  std::string TranscriptionHost() const {
    return transcription_address.has_value() ? *transcription_address : address;
  }

  // The route this endpoint travels on. `EffectiveRoute` rather than `RouteSpecFor`: an endpoint may name a
  // protocol its product's row does not list, in which case the route is the bare protocol, and
  // falling back to the product's first route would send the turn on the wrong protocol.
  const RouteSpec& Route() const { return EffectiveRoute(vendor, protocol); }
  Protocol ProtocolId() const { return protocol; }
};

// Required rather than defaulted: a file that never named a vendor is one whose author meant a
// different one, and the wrong address fails a long way from the line that is wrong.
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

// The fields a stored endpoint shares with an agents.json entry, read the one way both go
// through so their defaults cannot drift apart.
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

// The vendor entry an endpoint names, checking that it has an address: an empty one means the config
// wrote `"address": ""`, not that the vendor has none.
inline const Vendor& VendorForConfig(const Endpoint& cfg) {
  if (cfg.address.empty()) {
    throw GenericError("Missing address for vendor: " + std::string(VendorName(cfg.vendor)));
  }
  return VendorForId(cfg.vendor);
}

// An endpoint built from a vendor name alone: address and key come from the table and the
// environment it names. A vendor whose key variable is unset is reached without a key.
Endpoint EndpointForVendor(std::string_view vendor);

}  // namespace pu::model

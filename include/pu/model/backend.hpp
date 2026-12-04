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
#include "pu/model/gateway.hpp"
#include "pu/core/http_client.hpp"
#include "pu/core/json.hpp"
#include "pu/model/listing.hpp"


namespace pu::model {

struct Backend {
  GatewayId gateway = GatewayId::kOllama;
  // Absent is the product's first route; `ReadProtocol` refuses one the product does not carry.
  std::optional<Protocol> protocol;
  // Empty until a gateway's own host fills it. ReadBackendFields does, and so does every caller
  // that builds a backend from a name.
  std::string host;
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
  // Sent as the protocol's `response_format`. Present, a gateway that honours it either answers
  // conforming JSON or refuses the turn -- and a refused turn is better than a malformed tool
  // argument discovered two layers up.
  std::optional<boost::json::value> response_schema;
  // Advisory: nothing trims against it, because a gateway that truncates silently would turn a
  // wrong number into a bug nobody could see. Named, it outranks the product's catalogue.
  std::optional<int> context_window;
  // An audio server that is not the chat one. Absent means the chat host at the route's own
  // path, which is what a `llamacpp` backend wants and no cloud row offers. Naming a host here
  // makes the path read from the backend: an OpenAI-compatible transcription server is
  // `/v1/audio/transcriptions`, and no chat product's row says so.
  std::optional<std::string> transcription_host;
  std::string transcription_path;
  // A chat model and a speech-to-text model are different weights. Absent means `model`.
  std::optional<std::string> transcription_model;
  // Absent means `api_key`.
  std::optional<std::string> transcription_api_key;

  // The host `Transcribe` dials: the dedicated one when named, else the chat host.
  std::string TranscriptionHost() const {
    return transcription_host.has_value() ? *transcription_host : host;
  }

  // The route this backend travels on. `EffectiveRoute` rather than `RouteSpecFor`: a backend may name a
  // protocol its product's row does not list, in which case the route is the bare protocol, and
  // falling back to the product's first route would send the turn on the wrong protocol.
  const RouteSpec& Route() const {
    return protocol.has_value() ? EffectiveRoute(gateway, *protocol) : RouteSpecFor(gateway, std::nullopt);
  }

  Protocol ProtocolId() const { return Route().protocol; }
};

// Required rather than defaulted: a file that never named a gateway is one whose author meant a
// different one, and the wrong host fails a long way from the line that is wrong.
inline GatewayId ReadGateway(const boost::json::value& j) {
  const std::string name = json::ValueOrDefault<std::string>(j, "gateway", "");
  if (name.empty()) throw GenericError("Missing gateway in backend: name one of " + GatewayNames());
  const std::optional<GatewayId> parsed = ParseGatewayId(name);
  if (!parsed) throw GenericError("Unknown gateway: " + name);
  return *parsed;
}

// The route named by `"protocol"`. Any protocol this build speaks is accepted on any product.
inline std::optional<Protocol> ReadProtocol(const boost::json::value& j) {
  if (!json::HasKey(j, "protocol")) return std::nullopt;
  const std::string name = json::ValueOrDefault<std::string>(j, "protocol", "");
  if (name.empty()) return std::nullopt;
  const std::optional<Protocol> parsed = ParseProtocol(name);
  if (!parsed) {
    throw GenericError("Unknown protocol: " + name + "; name one of " +
                       std::string(ProtocolNamesList()));
  }
  return parsed;
}

// The fields a stored backend shares with an agents.json entry, read the one way both go
// through so their defaults cannot drift apart.
inline void ReadBackendFields(Backend& cfg, const boost::json::value& j) {
  cfg.gateway = ReadGateway(j);
  cfg.protocol = ReadProtocol(j);
  cfg.host = json::ValueOrDefault<std::string>(j, "host", "");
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
  cfg.transcription_host = json::OptionalOrDefault<std::string>(j, "transcription_host");
  cfg.transcription_path = json::ValueOrDefault<std::string>(j, "transcription_path", "");
  cfg.transcription_model = json::OptionalOrDefault<std::string>(j, "transcription_model");
  cfg.transcription_api_key = json::OptionalOrDefault<std::string>(j, "transcription_api_key");
  cfg.thinking = ReadThinkingLevel(j);
}

inline Backend ReadBackend(const boost::json::value& j) {
  Backend cfg;
  ReadBackendFields(cfg, j);
  return cfg;
}

inline void tag_invoke(boost::json::value_from_tag, boost::json::value& j,
                       const Backend& cfg) {
  j = {
      {"gateway", GatewayName(cfg.gateway)},
      {"host", cfg.host},
      {"model", cfg.model},
      {"api_key", cfg.api_key.value_or("")},
      {"temperature", cfg.temperature},
      {"thinking", ThinkingLevelName(cfg.thinking)},
  };
  // Only a route other than the product's first is written: naming the default would say what
  // its absence already says.
  if (cfg.protocol && *cfg.protocol != DefaultRoute(cfg.gateway).protocol)
    j.as_object()["protocol"] = ProtocolName(*cfg.protocol);
  if (cfg.max_tokens) j.as_object()["max_tokens"] = *cfg.max_tokens;
  if (cfg.top_p) j.as_object()["top_p"] = *cfg.top_p;
  if (cfg.seed) j.as_object()["seed"] = *cfg.seed;
  if (!cfg.stop.empty()) j.as_object()["stop"] = boost::json::value_from(cfg.stop);
  if (cfg.response_schema) j.as_object()["response_schema"] = *cfg.response_schema;
  if (cfg.context_window) j.as_object()["context_window"] = *cfg.context_window;
}

inline Backend tag_invoke(boost::json::value_to_tag<Backend>,
                                const boost::json::value& j) {
  return ReadBackend(j);
}

// The gateway entry a backend names, checking that it has a host: an empty one means the config
// wrote `"host": ""`, not that the gateway has none.
inline const Gateway& GatewayForConfig(const Backend& cfg) {
  if (cfg.host.empty()) {
    throw GenericError("Missing host for gateway: " + std::string(GatewayName(cfg.gateway)));
  }
  return GatewayForId(cfg.gateway);
}

// A backend built from a gateway name alone: host and key come from the table and the
// environment it names. A gateway whose key variable is unset is reached without a key.
Backend BackendForGateway(std::string_view gateway);

}  // namespace pu::model

// SPDX-License-Identifier: GPL-3.0-only
#include "pu/model/gateway.hpp"

#include "pu/model/backend.hpp"
#include "pu/core/text.hpp"

#include <array>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

// Only the facts about a product live here. Which provider a row opens is `llm`'s answer, so
// the table is written there and handed back through `InstallGatewayTable` -- that is what lets
// `model` be looked up from below `llm` while the factories stay above.
namespace pu::model {

namespace {

// The names are the protocols a reader would recognise, not the products that publish them.
constexpr std::array<std::string_view, static_cast<std::size_t>(kWireProtocolCount)> kProtocolNames = {
    "chat",       // kChatCompletions
    "ollama",     // kOllamaNative
    "messages",   // kMessages
    "responses",  // kResponses
};

}  // namespace

std::span<const std::string_view> ProtocolNames() { return kProtocolNames; }

std::string_view ProtocolName(WireProtocol protocol) {
  return kProtocolNames[static_cast<std::size_t>(protocol)];
}

std::optional<WireProtocol> ParseProtocol(std::string_view name) {
  for (std::size_t i = 0; i < kProtocolNames.size(); ++i) {
    if (kProtocolNames[i] == name) return static_cast<WireProtocol>(i);
  }
  return std::nullopt;
}

std::string_view ProtocolNamesList() {
  static const std::string list = text::Join(
      kProtocolNames, ", ", [](std::string_view name) { return std::string(name); });
  return list;
}

std::string DefaultHostFor(GatewayId id, std::optional<WireProtocol> protocol) {
  return std::string(WireFor(id, protocol).default_host);
}

std::string_view GatewayEndpointPath(GatewayId id) { return DefaultWire(id).endpoint_path; }

std::string_view GatewayTranscriptionPath(GatewayId id) {
  return DefaultWire(id).transcription_path;
}

const char* GatewayName(GatewayId id) { return GatewayForId(id).name.data(); }

std::string GatewayNames() {
  return text::Join(Gateways(), ", ", [](const Gateway& gateway) { return gateway.name; });
}

std::optional<GatewayId> ParseGatewayId(std::string_view name) {
  const Gateway* gateway = FindGateway(name);
  if (gateway == nullptr) return std::nullopt;
  return gateway->id;
}

std::string_view ApiKeyEnvFor(GatewayId id) { return GatewayForId(id).api_key_env; }

std::optional<std::string> ApiKeyFromEnvironment(GatewayId id) {
  const char* value = std::getenv(std::string(ApiKeyEnvFor(id)).c_str());
  if (value == nullptr || *value == '\0') return std::nullopt;
  return std::string(value);
}

bool GatewayKeyRequired(GatewayId id) { return GatewayForId(id).key_required; }

bool GatewayPrefixesAgentName(GatewayId id) { return GatewayForId(id).prefixes_agent_name; }

Billing GatewayBilling(GatewayId id, std::optional<WireProtocol> protocol) {
  // The route's own price where it states one, else the product's, so a product that prices its
  // wires alike says so once and one that does not says so where they differ.
  const WireVariant& route = WireFor(id, protocol);
  if (route.billing.kind != BillingKind::kNone) return route.billing;
  return GatewayForId(id).billing;
}

}  // namespace pu::model

// SPDX-License-Identifier: GPL-3.0-only
#include "pu/model/gateway.hpp"

#include "pu/llm/protocol_spec.hpp"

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

std::span<const std::string_view> ProtocolNames() {
  static const std::array<std::string_view, static_cast<std::size_t>(kProtocolCount)> names = [] {
    std::array<std::string_view, static_cast<std::size_t>(kProtocolCount)> out{};
    const std::span<const llm::ProtocolSpec> protocols = llm::ProtocolSpecs();
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = protocols[i].name;
    return out;
  }();
  return names;
}

std::string_view ProtocolName(Protocol protocol) {
  return llm::ProtocolSpecs()[static_cast<std::size_t>(protocol)].name;
}

std::optional<Protocol> ParseProtocol(std::string_view name) {
  const std::span<const std::string_view> names = ProtocolNames();
  for (std::size_t i = 0; i < names.size(); ++i) {
    if (names[i] == name) return static_cast<Protocol>(i);
  }
  return std::nullopt;
}

std::string_view ProtocolNamesList() {
  static const std::string list = text::Join(
      ProtocolNames(), ", ", [](std::string_view name) { return std::string(name); });
  return list;
}

std::string DefaultHostFor(GatewayId id, std::optional<Protocol> protocol) {
  return std::string(RouteSpecFor(id, protocol).default_host);
}

std::string_view GatewayTranscriptionPath(GatewayId id) {
  return DefaultRoute(id).transcription_path;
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

Billing GatewayBilling(GatewayId id, std::optional<Protocol> protocol) {
  // The route's own price where it states one, else the product's, so a product that prices its
  // protocols alike says so once and one that does not says so where they differ.
  const RouteSpec& route = RouteSpecFor(id, protocol);
  if (route.billing.kind != BillingKind::kNone) return route.billing;
  return GatewayForId(id).billing;
}

}  // namespace pu::model

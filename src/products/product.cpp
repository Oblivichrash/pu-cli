// SPDX-License-Identifier: GPL-3.0-only
#include "pu/products/product.hpp"

#include "pu/llm/protocol_spec.hpp"

#include "pu/products/model_binding.hpp"
#include "pu/core/text.hpp"

#include <array>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

namespace pu::products {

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

std::string DefaultAddressFor(ProductId id, std::optional<Protocol> protocol) {
  return std::string(RouteSpecFor(id, protocol).default_address);
}

std::string_view ProductTranscriptionPath(ProductId id) {
  return DefaultRoute(id).transcription_path;
}

const char* ProductName(ProductId id) { return ProductForId(id).name.data(); }

std::string ProductNames() {
  return text::Join(Products(), ", ", [](const Product& product) { return product.name; });
}

std::optional<ProductId> ParseProductId(std::string_view name) {
  const Product* product = FindProduct(name);
  if (product == nullptr) return std::nullopt;
  return product->id;
}

std::string_view ApiKeyEnvFor(ProductId id) { return ProductForId(id).api_key_env; }

std::optional<std::string> ApiKeyFromEnvironment(ProductId id) {
  const char* value = std::getenv(std::string(ApiKeyEnvFor(id)).c_str());
  if (value == nullptr || *value == '\0') return std::nullopt;
  return std::string(value);
}

bool RouteKeyRequired(ProductId id, Protocol protocol) {
  return RouteSpecFor(id, protocol).key_requirement == KeyRequirement::kRequired;
}

bool ProductPrefixesAgentName(ProductId id) { return ProductForId(id).prefixes_agent_name; }

Billing ProductBilling(ProductId id, std::optional<Protocol> protocol) {
  const RouteSpec& route = RouteSpecFor(id, protocol);
  if (route.billing.kind != BillingKind::kNone) return route.billing;
  return ProductForId(id).billing;
}

}  // namespace pu::products

// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include "pu/config/error.hpp"
#include "pu/products/route_adapter.hpp"

#include <span>
#include <string>
#include <system_error>
#include <vector>

namespace pu::products {
namespace {

const std::vector<std::span<const products::Product>>& ProductGroups() {
  static const std::vector<std::span<const products::Product>> groups = {
      OllamaRows(),
      OpenAIRows(),
      DeepSeekRows(),
      NimRows(),
      WorkBuddyRows(),
      LlamaCppRows(),
      AnthropicRows(),
  };
  return groups;
}

}  // namespace

std::span<const products::Product> RegisteredRows() {
  static const std::vector<products::Product> all = [] {
    std::vector<products::Product> products;
    for (const auto& group : ProductGroups()) {
      products.insert(products.end(), group.begin(), group.end());
    }
    return products;
  }();
  return all;
}

}  // namespace pu::products

namespace pu::products {

std::span<const Product> Products() { return pu::products::RegisteredRows(); }

const Product* FindProduct(std::string_view name) {
  for (const Product& product : Products()) {
    if (product.name == name) return &product;
  }
  return nullptr;
}

const Product& ProductForId(ProductId id) {
  for (const Product& product : Products()) {
    if (product.id == id) return product;
  }
  throw std::system_error{config::errc::invalid_config,
                          "No product answers for " + std::to_string(static_cast<int>(id))};
}

const RouteSpec& RouteSpecFor(ProductId id, std::optional<Protocol> protocol) {
  const Product& product = ProductForId(id);
  if (!protocol.has_value()) return product.routes.front();
  for (const RouteSpec& route : product.routes) {
    if (route.protocol == *protocol) return route;
  }
  std::string supported;
  for (const RouteSpec& route : product.routes) {
    if (!supported.empty()) supported += ", ";
    supported += ProtocolName(route.protocol);
  }
  throw std::system_error{
      config::errc::invalid_config,
      "Product '" + std::string(product.name) + "' does not support protocol '" +
          std::string(ProtocolName(*protocol)) + "'. Supported protocols: " + supported};
}

bool CarriesProtocol(ProductId id, Protocol protocol) {
  for (const RouteSpec& route : ProductForId(id).routes) {
    if (route.protocol == protocol) return true;
  }
  return false;
}

std::shared_ptr<products::RouteAdapter> RouteAdapterFor(ProductId id, Protocol protocol) {
  const RouteSpec& route = RouteSpecFor(id, protocol);
  if (route.make_adapter == nullptr) {
    throw std::system_error{config::errc::invalid_config,
                            "Route has no product adapter: " + std::string(ProductName(id)) + " " +
                                std::string(ProtocolName(protocol))};
  }
  return route.make_adapter();
}

}  // namespace pu::products

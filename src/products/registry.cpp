// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include "pu/config/error.hpp"

#include <span>
#include <string>
#include <system_error>
#include <vector>

namespace pu::products {
namespace {

const std::vector<std::span<const model::Product>>& ProductGroups() {
  static const std::vector<std::span<const model::Product>> groups = {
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

std::span<const model::Product> RegisteredRows() {
  static const std::vector<model::Product> all = [] {
    std::vector<model::Product> products;
    for (const auto& group : ProductGroups()) {
      products.insert(products.end(), group.begin(), group.end());
    }
    return products;
  }();
  return all;
}

}  // namespace pu::products

namespace pu::model {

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

std::vector<std::string> RouteEffortNames(ProductId id, Protocol protocol) {
  const RouteSpec& route = RouteSpecFor(id, protocol);
  return route.effort_names ? route.effort_names() : std::vector<std::string>{};
}

bool CarriesProtocol(ProductId id, Protocol protocol) {
  for (const RouteSpec& route : ProductForId(id).routes) {
    if (route.protocol == protocol) return true;
  }
  return false;
}

AttachmentFormat RouteAttachments(ProductId, Protocol protocol) {
  return llm::ProtocolSpecFor(protocol).attachments;
}

std::string ProductsTakingFiles() {
  std::string names;
  for (const Product& product : Products()) {
    bool takes_files = false;
    for (const RouteSpec& route : product.routes) {
      if (llm::ProtocolSpecFor(route.protocol).attachments == AttachmentFormat::kMessagesBlocks) takes_files = true;
    }
    if (!takes_files) continue;
    if (!names.empty()) names += " or ";
    names += product.name;
  }
  return names;
}

}  // namespace pu::model

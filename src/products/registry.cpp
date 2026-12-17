// SPDX-License-Identifier: GPL-3.0-only
#include "products/product_support.hpp"

#include "pu/config/error.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <vector>

namespace pu::products {
namespace {

const std::array rows = {
    OllamaRows(),
    OpenAIRows(),
    DeepSeekRows(),
    NvidiaRows(),
    TencentRows(),
    LlamaCppRows(),
    AnthropicRows(),
};

const model::Product& ProductFor(model::ProductId id) {
  for (const auto& product_rows : rows) {
    for (const model::Product& product : product_rows) {
      if (product.id == id) return product;
    }
  }
  throw std::system_error{config::errc::invalid_config,
                          "No product answers for " + std::to_string(static_cast<int>(id))};
}

model::RouteSpec DerivedRoute(model::ProductId id, model::Protocol protocol) {
  const model::Product& product = ProductFor(id);
  const model::RouteSpec& first = product.routes.front();
  const llm::ProtocolSpec& shape = ProtocolSpecFor(protocol);
  return model::RouteSpec{
      .protocol = protocol,
      .default_address = first.default_address,
      .make_listing = first.make_listing,
      .listing_headers = first.listing_headers,
      .transcription_path = {},
      .attachments = shape.attachments,
      .static_headers = first.static_headers,
      .per_turn_headers = first.per_turn_headers,
      .billing = first.billing,
      .key_requirement = first.key_requirement,
      .keys = KeysFor(protocol),
      .usage_shape = first.usage_shape,
      .effort_names = protocol == model::Protocol::kOllamaNative ? OllamaEfforts : nullptr,
  };
}

}  // namespace

std::span<const model::Product> RegisteredRows() {
  static const std::array<model::Product, kProductCount> all = [] {
    std::array<model::Product, kProductCount> out{};
    std::size_t index = 0;
    for (const auto& product_rows : rows) {
      for (const model::Product& product : product_rows) {
        if (index < out.size()) out[index++] = product;
      }
    }
    return out;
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

const Product& ProductForId(ProductId id) { return pu::products::ProductFor(id); }

const RouteSpec& RouteSpecFor(ProductId id, std::optional<Protocol> protocol) {
  const std::span<const RouteSpec> protocols = ProductForId(id).routes;
  if (protocol.has_value()) {
    for (const RouteSpec& route : protocols) {
      if (route.protocol == *protocol) return route;
    }
  }
  return protocols.front();
}

const RouteSpec& EffectiveRoute(ProductId id, Protocol protocol) {
  const RouteSpec& listed = RouteSpecFor(id, protocol);
  if (listed.protocol == protocol) return listed;

  static std::array<
      std::array<std::optional<RouteSpec>, static_cast<std::size_t>(kProtocolCount)>,
      static_cast<std::size_t>(pu::products::kProductCount)>
      derived{};
  auto& slot = derived[static_cast<std::size_t>(id)][static_cast<std::size_t>(protocol)];
  if (!slot.has_value()) slot = pu::products::DerivedRoute(id, protocol);
  return *slot;
}

std::vector<std::string> RouteEffortNames(ProductId id, Protocol protocol) {
  const RouteSpec& route = EffectiveRoute(id, protocol);
  return route.effort_names ? route.effort_names() : std::vector<std::string>{};
}

bool CarriesProtocol(ProductId id, Protocol protocol) {
  for (const RouteSpec& route : ProductForId(id).routes) {
    if (route.protocol == protocol) return true;
  }
  return false;
}

AttachmentFormat RouteAttachments(ProductId id, Protocol protocol) {
  return EffectiveRoute(id, protocol).attachments;
}

std::string ProductsTakingFiles() {
  std::string names;
  for (const Product& product : Products()) {
    bool takes_files = false;
    for (const RouteSpec& route : product.routes) {
      if (route.attachments == AttachmentFormat::kMessagesBlocks) takes_files = true;
    }
    if (!takes_files) continue;
    if (!names.empty()) names += " or ";
    names += product.name;
  }
  return names;
}

}  // namespace pu::model

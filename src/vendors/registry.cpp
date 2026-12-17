// SPDX-License-Identifier: GPL-3.0-only
#include "vendors/vendor_support.hpp"

#include "pu/config/error.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <vector>

namespace pu::vendors {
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

const model::Vendor& VendorFor(model::VendorId id) {
  for (const auto& vendor_rows : rows) {
    for (const model::Vendor& vendor : vendor_rows) {
      if (vendor.id == id) return vendor;
    }
  }
  throw std::system_error{config::errc::invalid_config,
                          "No vendor answers for " + std::to_string(static_cast<int>(id))};
}

model::RouteSpec DerivedRoute(model::VendorId id, model::Protocol protocol) {
  const model::Vendor& vendor = VendorFor(id);
  const model::RouteSpec& first = vendor.routes.front();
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

std::span<const model::Vendor> RegisteredRows() {
  static const std::array<model::Vendor, kVendorCount> all = [] {
    std::array<model::Vendor, kVendorCount> out{};
    std::size_t index = 0;
    for (const auto& vendor_rows : rows) {
      for (const model::Vendor& vendor : vendor_rows) {
        if (index < out.size()) out[index++] = vendor;
      }
    }
    return out;
  }();
  return all;
}

}  // namespace pu::vendors

namespace pu::model {

std::span<const Vendor> Vendors() { return pu::vendors::RegisteredRows(); }

const Vendor* FindVendor(std::string_view name) {
  for (const Vendor& vendor : Vendors()) {
    if (vendor.name == name) return &vendor;
  }
  return nullptr;
}

const Vendor& VendorForId(VendorId id) { return pu::vendors::VendorFor(id); }

const RouteSpec& RouteSpecFor(VendorId id, std::optional<Protocol> protocol) {
  const std::span<const RouteSpec> protocols = VendorForId(id).routes;
  if (protocol.has_value()) {
    for (const RouteSpec& route : protocols) {
      if (route.protocol == *protocol) return route;
    }
  }
  return protocols.front();
}

const RouteSpec& EffectiveRoute(VendorId id, Protocol protocol) {
  const RouteSpec& listed = RouteSpecFor(id, protocol);
  if (listed.protocol == protocol) return listed;

  static std::array<
      std::array<std::optional<RouteSpec>, static_cast<std::size_t>(kProtocolCount)>,
      static_cast<std::size_t>(pu::vendors::kVendorCount)>
      derived{};
  auto& slot = derived[static_cast<std::size_t>(id)][static_cast<std::size_t>(protocol)];
  if (!slot.has_value()) slot = pu::vendors::DerivedRoute(id, protocol);
  return *slot;
}

std::vector<std::string> RouteEffortNames(VendorId id, Protocol protocol) {
  const RouteSpec& route = EffectiveRoute(id, protocol);
  return route.effort_names ? route.effort_names() : std::vector<std::string>{};
}

bool CarriesProtocol(VendorId id, Protocol protocol) {
  for (const RouteSpec& route : VendorForId(id).routes) {
    if (route.protocol == protocol) return true;
  }
  return false;
}

AttachmentFormat RouteAttachments(VendorId id, Protocol protocol) {
  return EffectiveRoute(id, protocol).attachments;
}

std::string VendorsTakingFiles() {
  std::string names;
  for (const Vendor& vendor : Vendors()) {
    bool takes_files = false;
    for (const RouteSpec& route : vendor.routes) {
      if (route.attachments == AttachmentFormat::kMessagesBlocks) takes_files = true;
    }
    if (!takes_files) continue;
    if (!names.empty()) names += " or ";
    names += vendor.name;
  }
  return names;
}

}  // namespace pu::model

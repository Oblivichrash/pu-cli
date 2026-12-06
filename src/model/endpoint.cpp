// SPDX-License-Identifier: GPL-3.0-only
#include "pu/model/endpoint.hpp"

#include "pu/model/vendor.hpp"
#include "pu/core/base.hpp"

#include <memory>
#include <utility>

namespace pu::model {

// The table's own accessors -- `DefaultHostFor`, `VendorName`, `ParseVendorId` and the rest --
// are defined once, in vendor.cpp, which is the file that exists for them. They were defined
// here as well, identically, and GNU ld silently picked one of the two; MSVC reports LNK2005
// instead.

Endpoint EndpointForVendor(std::string_view vendor) {
  const std::optional<VendorId> id = ParseVendorId(vendor);
  if (!id) {
    throw pu::GenericError("Unknown vendor: " + std::string(vendor) + "; name one of " +
                           VendorNames());
  }
  Endpoint cfg;
  cfg.vendor = *id;
  cfg.protocol = DefaultRoute(*id).protocol;
  cfg.address = DefaultHostFor(*id, cfg.protocol);
  cfg.api_key = ApiKeyFromEnvironment(*id);
  return cfg;
}

}  // namespace pu::model

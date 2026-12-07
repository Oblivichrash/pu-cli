// SPDX-License-Identifier: GPL-3.0-only
#include "pu/error/errc.hpp"
#include "pu/error/classify.hpp"
#include <system_error>
#include "pu/model/endpoint.hpp"

#include "pu/model/vendor.hpp"


#include <memory>
#include <utility>

namespace pu::model {


Endpoint EndpointForVendor(std::string_view vendor) {
  const std::optional<VendorId> id = ParseVendorId(vendor);
  if (!id) {
    throw std::system_error{errc::invalid_config, "Unknown vendor: " + std::string(vendor) + "; name one of " +
                           VendorNames()};
  }
  Endpoint cfg;
  cfg.vendor = *id;
  cfg.protocol = DefaultRoute(*id).protocol;
  cfg.address = DefaultAddressFor(*id, cfg.protocol);
  cfg.api_key = ApiKeyFromEnvironment(*id);
  return cfg;
}

}  // namespace pu::model

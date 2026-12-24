// SPDX-License-Identifier: GPL-3.0-only
#include "pu/products/profile.hpp"

namespace pu::products {

ModelProfile ProfileOf(const ModelEntry& entry) {
  ModelProfile profile;
  profile.images = entry.caps.supports_images;
  profile.max_input_tokens = entry.caps.max_input_tokens;
  profile.reasoning = entry.caps.reasoning;
  profile.supported_endpoints = entry.caps.supported_endpoints;
  return profile;
}

}  // namespace pu::products

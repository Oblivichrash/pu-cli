// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <optional>

#include "pu/products/listing.hpp"
#include "pu/products/reasoning.hpp"

namespace pu::products {

struct ModelProfile {
  std::optional<bool> images;
  std::optional<int> max_input_tokens;
  std::optional<ReasoningSupport> reasoning;
  std::vector<std::string> supported_endpoints;
};

ModelProfile ProfileOf(const ModelEntry& entry);

}  // namespace pu::products

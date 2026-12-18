// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <optional>

#include "pu/model/listing.hpp"
#include "pu/model/reasoning.hpp"

namespace pu::model {

struct ModelProfile {
  std::optional<bool> images;
  std::optional<int> max_input_tokens;
  std::optional<ReasoningSupport> reasoning;
};

ModelProfile ProfileOf(const ModelEntry& entry);

}  // namespace pu::model

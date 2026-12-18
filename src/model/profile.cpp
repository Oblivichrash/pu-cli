// SPDX-License-Identifier: GPL-3.0-only
#include "pu/model/profile.hpp"

namespace pu::model {

ModelProfile ProfileOf(const ModelEntry& entry) {
  ModelProfile profile;
  profile.images = entry.caps.supports_images;
  profile.max_input_tokens = entry.caps.max_input_tokens;
  profile.reasoning = entry.caps.reasoning;
  return profile;
}

}  // namespace pu::model

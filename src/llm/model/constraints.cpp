// SPDX-License-Identifier: GPL-3.0-only
#include "pu/model/constraints.hpp"


namespace pu::model {

ModelConstraints ConstraintsOf(const ModelEntry& entry) {
  ModelConstraints constraints;
  const Capabilities& caps = entry.caps;

  if (caps.only_reasoning) {
    constraints.effort = ModelConstraints::Effort::kRequired;
  } else if (caps.supports_reasoning) {
    constraints.effort = ModelConstraints::Effort::kNone;
  }
  constraints.levels = caps.efforts;
  if (caps.supports_images) constraints.images = true;
  constraints.max_input_tokens = caps.max_input_tokens;
  return constraints;
}

}  // namespace pu::model

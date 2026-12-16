// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "pu/model/listing.hpp"

namespace pu::model {

// What a catalogue said about one model that the build acts on rather than merely
// shows. Every field is read from the model's entry: the catalogue is the only place
// the fact lives.
//
// A fact the catalogue did not state stays unstated. `effort == kUnstated` is not
// "the model takes no level", and `images == std::nullopt` is not "no picture".
struct ModelConstraints {
  enum class Effort {
    kUnstated,
    kRequired,  // `only_reasoning`: the model answers only with a level
    kNone,      // `supports_reasoning` without `only_reasoning`
  };

  Effort effort = Effort::kUnstated;
  std::vector<std::string> levels;  // the level words the model answers, when published
  std::optional<bool> images;       // does the model accept a picture
  int max_input_tokens = 0;         // 0: the catalogue said nothing

  bool NeedsLevel() const { return effort == Effort::kRequired; }
};

// A model's constraints from the catalogue entry that names it; an entry the catalogue
// does not list leaves everything unstated except what `caps` carried.
ModelConstraints ConstraintsOf(const ModelEntry& entry);

}  // namespace pu::model

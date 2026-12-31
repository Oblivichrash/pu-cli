// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>

namespace pu::products {

// Where a speech request goes and what it asks for. `llm::Transcribe` takes it,
// `config` reads it from an agent entry and `runtime` hands it out; it cannot
// belong to any of them, so it sits with the rest of the product vocabulary.
struct TranscriptionConfig {
  std::string address;
  std::string path;
  std::string model;
  std::string api_key;
};

struct TranscriptionPatch {
  std::string address;
  std::string path;
  std::string model;
};

}  // namespace pu::products

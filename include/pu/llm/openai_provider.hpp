// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/llm/openai_protocol.hpp"

#include <memory>

namespace pu {

class OpenAIProvider final : public OpenAIProtocol {
 public:
  using Config = OpenAIProtocol::Config;

  explicit OpenAIProvider(const Config& config, std::shared_ptr<pu::http::HttpClient> http);
};

}  // namespace pu

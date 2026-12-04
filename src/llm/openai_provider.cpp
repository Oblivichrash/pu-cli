// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/openai_provider.hpp"

namespace pu {

OpenAIProvider::OpenAIProvider(const Config& config, std::shared_ptr<pu::http::HttpClient> http)
    : OpenAIProtocol(config, std::move(http)) {}

}  // namespace pu

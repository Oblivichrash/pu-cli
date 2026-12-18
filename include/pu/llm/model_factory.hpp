// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "pu/model/model_binding.hpp"
#include "pu/model/listing.hpp"
#include "pu/model/profile.hpp"

namespace pu {
class LLMProvider;
namespace http {
class HttpClient;
}  // namespace http
}  // namespace pu

namespace pu::llm {

std::unique_ptr<pu::LLMProvider> CreateProvider(
    const model::ModelBinding& cfg, std::shared_ptr<pu::http::HttpClient> http,
    const std::optional<model::ModelProfile>& profile = std::nullopt);

std::vector<model::ModelEntry> ListModels(const model::ModelBinding& cfg, pu::http::HttpClient& http);

}  // namespace pu::llm

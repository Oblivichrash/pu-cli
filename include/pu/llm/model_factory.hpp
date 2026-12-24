// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "pu/products/model_binding.hpp"
#include "pu/products/model_listing.hpp"
#include "pu/products/profile.hpp"

namespace pu {
class LLMProvider;
namespace http {
class HttpClient;
}  // namespace http
}  // namespace pu

namespace pu::llm {

std::unique_ptr<pu::LLMProvider> CreateProvider(
    const products::ModelBinding& cfg, std::shared_ptr<pu::http::HttpClient> http,
    const std::optional<products::ModelProfile>& profile = std::nullopt);

std::vector<products::ModelEntry> ListModels(const products::ModelBinding& cfg, pu::http::HttpClient& http);

}  // namespace pu::llm

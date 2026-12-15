// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include <memory>
#include <string>
#include <vector>

#include "pu/model/model_binding.hpp"
#include "pu/model/listing.hpp"

namespace pu {
class LLMProvider;
namespace http {
class HttpClient;
}  // namespace http
}  // namespace pu

namespace pu::llm {

std::unique_ptr<pu::LLMProvider> CreateProvider(const model::ModelBinding& cfg,
                                               std::shared_ptr<pu::http::HttpClient> http);

std::vector<model::ModelEntry> ListModels(const model::ModelBinding& cfg, pu::http::HttpClient& http);
std::vector<model::ModelEntry> ListModels(const model::ModelBinding& cfg, pu::http::HttpClient& http,
                                          const model::CatalogShape& shape);

}  // namespace pu::llm

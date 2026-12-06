// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include <memory>
#include <string>
#include <vector>

#include "pu/model/endpoint.hpp"
#include "pu/model/listing.hpp"

namespace pu {
class LLMProvider;
namespace http {
class HttpClient;
}  // namespace http
}  // namespace pu

namespace pu::llm {

std::unique_ptr<pu::LLMProvider> CreateEndpoint(const model::Endpoint& cfg,
                                               std::shared_ptr<pu::http::HttpClient> http);

std::vector<model::ModelEntry> ListModels(const model::Endpoint& cfg, pu::http::HttpClient& http);
std::vector<model::ModelEntry> ListModels(const model::Endpoint& cfg, pu::http::HttpClient& http,
                                          const model::CatalogShape& shape);

}  // namespace pu::llm

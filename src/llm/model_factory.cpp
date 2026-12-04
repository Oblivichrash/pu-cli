// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/model_factory.hpp"

#include "pu/core/http_client.hpp"
#include "pu/core/json.hpp"
#include "pu/core/text.hpp"
#include "pu/llm/llm_provider.hpp"
#include "pu/llm/model_listing.hpp"
#include "pu/llm/transcribe.hpp"

#include <memory>
#include <utility>

namespace pu::llm {

std::unique_ptr<pu::LLMProvider> CreateBackend(const model::Backend& cfg,
                                               std::shared_ptr<pu::http::HttpClient> http) {
  // `GatewayForConfig` is what refuses a backend with no host; the route it then answers is
  // the one the backend named, or the product's default.
  model::GatewayForConfig(cfg);
  return cfg.Route().make_provider(cfg, std::move(http));
}

std::vector<model::ModelEntry> ListModels(const model::Backend& cfg, pu::http::HttpClient& http) {
  const std::unique_ptr<pu::ModelLister> listing = cfg.Route().make_listing();
  return listing->ListModels(cfg.host, cfg.api_key.value_or(""), http);
}

}  // namespace pu::llm

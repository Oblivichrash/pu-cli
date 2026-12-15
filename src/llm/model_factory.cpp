// SPDX-License-Identifier: GPL-3.0-only
#include "pu/config/error.hpp"
#include "pu/llm/error.hpp"
#include <system_error>
#include "pu/llm/model_factory.hpp"

#include "pu/core/http_client.hpp"
#include "pu/core/json.hpp"
#include "pu/core/text.hpp"
#include "pu/llm/llm_provider.hpp"
#include "pu/llm/model_listing.hpp"
#include "pu/llm/protocol_spec.hpp"
#include "pu/llm/transcribe.hpp"

#include <memory>
#include <utility>

namespace pu::llm {
namespace {

// A vendor that reads a key and has none is refused here, by name, rather
// than answered by the vendor with a status the page cannot explain.
void RequireVendorKey(const model::ModelBinding& cfg) {
  if (!model::VendorKeyRequired(cfg.vendor)) return;
  if (cfg.api_key && !cfg.api_key->empty()) return;
  throw std::system_error{config::errc::invalid_config, std::string(model::VendorName(cfg.vendor)) + " reads its key from " +
                         std::string(model::ApiKeyEnvFor(cfg.vendor)) + ", which is not set"};
}

}  // namespace

std::unique_ptr<pu::LLMProvider> CreateProvider(const model::ModelBinding& cfg,
                                               std::shared_ptr<pu::http::HttpClient> http) {
  model::VendorForConfig(cfg);
  RequireVendorKey(cfg);
  return ShapeOf(cfg.Route()).make_provider(cfg, std::move(http));
}

std::vector<model::ModelEntry> ListModels(const model::ModelBinding& cfg, pu::http::HttpClient& http) {
  RequireVendorKey(cfg);
  const std::unique_ptr<pu::llm::ModelLister> listing = cfg.Route().make_listing();
  return listing->ListModels(cfg.address, cfg.api_key.value_or(""), http);
}

std::vector<model::ModelEntry> ListModels(const model::ModelBinding& cfg, pu::http::HttpClient& http,
                                          const model::CatalogShape& shape) {
  RequireVendorKey(cfg);
  const std::string url = cfg.address + (shape.path.empty() ? "/models" : shape.path);
  return ReadCatalogue(url, cfg.api_key.value_or(""), {}, http, shape);
}

}  // namespace pu::llm

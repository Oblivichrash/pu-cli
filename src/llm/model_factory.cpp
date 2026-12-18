// SPDX-License-Identifier: GPL-3.0-only
#include "pu/config/error.hpp"
#include "pu/llm/error.hpp"
#include <system_error>
#include "pu/llm/model_factory.hpp"

#include "pu/core/error.hpp"
#include "pu/core/http_client.hpp"
#include "pu/core/json.hpp"
#include "pu/core/text.hpp"
#include "llm/catalogue_cache.hpp"
#include "pu/llm/llm_provider.hpp"
#include "pu/llm/model_listing.hpp"
#include "pu/llm/protocol_spec.hpp"
#include "pu/llm/transcribe.hpp"

#include <algorithm>
#include <memory>
#include <iterator>
#include <utility>

namespace pu::llm {
namespace {

// A route that reads a key and has none is refused here, by name, rather
// than answered by the product with a status the page cannot explain.
void RequireRouteKey(const model::ModelBinding& cfg) {
  if (!model::RouteKeyRequired(cfg.product, cfg.protocol)) return;
  if (cfg.api_key && !cfg.api_key->empty()) return;
  throw std::system_error{config::errc::invalid_config,
                         std::string(model::ProductName(cfg.product)) + " " +
                             std::string(model::ProtocolName(cfg.protocol)) +
                             " reads its key from " +
                             std::string(model::ApiKeyEnvFor(cfg.product)) + ", which is not set"};
}

}  // namespace

std::unique_ptr<pu::LLMProvider> CreateProvider(const model::ModelBinding& cfg,
                                               std::shared_ptr<pu::http::HttpClient> http) {
  model::ProductForConfig(cfg);
  RequireRouteKey(cfg);
  return ShapeOf(cfg.Route()).make_provider(cfg, std::move(http));
}

std::vector<model::ModelEntry> ListModels(const model::ModelBinding& cfg, pu::http::HttpClient& http) {
  RequireRouteKey(cfg);
  const CatalogueKey key{std::string(model::ProductName(cfg.product)), cfg.address,
                         cfg.api_key.value_or("")};
  if (const std::optional<CatalogueCache::Entry> cached =
          CatalogueCache::Instance().Find(key)) {
    // A failed read is kept so an outage is felt once, but it is not an answer:
    // "empty" would read as the product listing nothing, so the caller still sees
    // the failure, without the wire being asked again.
    if (cached->failed) {
      throw std::system_error{core::errc::timed_out,
                              "the catalogue at " + cfg.address + " was just unread"};
    }
    return cached->models;
  }
  const model::RouteSpec& route = cfg.Route();
  const std::unique_ptr<pu::llm::ModelLister> listing =
      route.make_listing ? route.make_listing() : ShapeOf(route).make_listing();
  try {
    std::vector<model::ModelEntry> models =
        listing->ListModels(cfg.address, cfg.api_key.value_or(""), http);
    CatalogueCache::Instance().Store(key, models);
    return models;
  } catch (const std::system_error& e) {
    // An outage the cache is for; a shape the lister refuses is an answer the
    // upstream gave, and the next read should ask for a fresh one.
    static const llm::errc kAnswers[] = {llm::errc::bad_response, llm::errc::provider_refused,
                                         llm::errc::not_supported};
    const bool an_answer = std::any_of(std::begin(kAnswers), std::end(kAnswers),
                                       [&](llm::errc kind) { return e.code() == kind; });
    if (!an_answer) CatalogueCache::Instance().StoreFailure(key);
    throw;
  }
}

std::vector<model::ModelEntry> ListModels(const model::ModelBinding& cfg, pu::http::HttpClient& http,
                                          const model::CatalogShape& shape) {
  RequireRouteKey(cfg);
  const std::string url = cfg.address + (shape.path.empty() ? "/models" : shape.path);
  return ReadCatalogue(url, cfg.api_key.value_or(""), {}, http, shape);
}

}  // namespace pu::llm

// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/error.hpp"
#include "pu/core/provider_error.hpp"
#include <system_error>
#include "pu/llm/model_factory.hpp"

#include "pu/core/http_client.hpp"
#include "pu/core/json.hpp"
#include "pu/core/text.hpp"
#include "products/catalogue_cache.hpp"
#include "pu/llm/llm_provider.hpp"
#include "pu/products/model_listing.hpp"
#include "pu/llm/protocol_spec.hpp"
#include "pu/products/route_adapter.hpp"
#include "pu/llm/transcribe.hpp"
#include "pu/products/profile.hpp"

#include <algorithm>
#include <memory>
#include <iterator>
#include <utility>

namespace pu::llm {
namespace {

// A route that reads a key and has none is refused here, by name, rather
// than answered by the product with a status the page cannot explain.
void RequireRouteKey(const products::ModelBinding& cfg) {
  if (!products::RouteKeyRequired(cfg.product, cfg.protocol)) return;
  if (cfg.api_key && !cfg.api_key->empty()) return;
  throw std::system_error{config::errc::invalid_config,
                         std::string(products::ProductName(cfg.product)) + " " +
                             std::string(products::ProtocolName(cfg.protocol)) +
                             " reads its key from " +
                             std::string(products::ApiKeyEnvFor(cfg.product)) + ", which is not set"};
}

std::vector<products::ModelEntry> ListModelsWithAdapter(
    const products::ModelBinding& cfg, pu::http::HttpClient& http,
    const std::shared_ptr<products::RouteAdapter>& adapter) {
  const products::CatalogueKey key{std::string(products::ProductName(cfg.product)), cfg.address,
                         cfg.api_key.value_or("")};
  if (const std::optional<products::CatalogueCache::Entry> cached =
          products::CatalogueCache::Instance().Find(key)) {
    if (cached->failed) {
      throw std::system_error{core::errc::timed_out,
                              "the catalogue at " + cfg.address + " was just unread"};
    }
    return cached->models;
  }
  const std::unique_ptr<products::ModelLister> listing = adapter->MakeListing();
  if (!listing) {
    throw std::system_error{core::provider_errc::not_supported,
                            "this route does not publish a model catalogue"};
  }
  try {
    std::vector<products::ModelEntry> models =
        listing->ListModels(cfg.address, cfg.api_key.value_or(""), http);
    products::CatalogueCache::Instance().Store(key, models);
    return models;
  } catch (const std::system_error& e) {
    static const core::provider_errc kAnswers[] = {core::provider_errc::bad_response, core::provider_errc::provider_refused,
                                         core::provider_errc::not_supported};
    const bool an_answer = std::any_of(std::begin(kAnswers), std::end(kAnswers),
                                       [&](core::provider_errc kind) { return e.code() == kind; });
    if (!an_answer) products::CatalogueCache::Instance().StoreFailure(key);
    throw;
  }
}

}  // namespace

std::unique_ptr<pu::LLMProvider> CreateProvider(
    const products::ModelBinding& cfg, std::shared_ptr<pu::http::HttpClient> http,
    const std::optional<products::ModelProfile>& profile) {
  products::ProductForConfig(cfg);
  RequireRouteKey(cfg);
  const std::shared_ptr<products::RouteAdapter> adapter =
      products::RouteAdapterFor(cfg.product, cfg.protocol);

  products::ProviderContext context;
  context.route = adapter;
  try {
    context.reasoning = adapter->ResolveReasoning(
        cfg.reasoning, profile.value_or(products::ModelProfile{}));
  } catch (const std::invalid_argument& e) {
    throw std::system_error{core::provider_errc::not_supported, e.what()};
  }
  return ShapeOf(cfg.Route()).make_provider(cfg, std::move(http), std::move(context));
}

std::vector<products::ModelEntry> ListModels(const products::ModelBinding& cfg, pu::http::HttpClient& http) {
  RequireRouteKey(cfg);
  const std::shared_ptr<products::RouteAdapter> adapter =
      products::RouteAdapterFor(cfg.product, cfg.protocol);
  return ListModelsWithAdapter(cfg, http, adapter);
}

}  // namespace pu::llm

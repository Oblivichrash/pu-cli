// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/json.hpp>

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "pu/core/http_client.hpp"
#include "pu/products/model_listing.hpp"
#include "pu/products/reasoning.hpp"

namespace pu::products {

// Internal extension of ModelLister: a product route supplies its catalogue
// target (shape and URL) to the probe and unread-field diagnostics.
class CatalogueTargetProvider {
 public:
  virtual ~CatalogueTargetProvider() = default;
  virtual std::optional<ListingTarget> Target(const std::string& address) const = 0;
};

// One data-driven lister for every catalogue shape. The shape describes the
// wire fields; the optional hooks carry only what cannot be expressed as data.
class ShapeModelLister final : public ModelLister, public CatalogueTargetProvider {
 public:
  using UrlBuilder = std::function<std::string(const std::string&)>;
  using HeadersBuilder = std::function<std::vector<std::string>(const std::string&)>;
  using Parser = std::function<std::vector<ModelEntry>(
      const boost::json::value&, const std::string&, const CatalogShape&,
      const ReasoningDialect&)>;

  struct Options {
    CatalogShape shape;
    ReasoningDialect dialect = NoneEffortDialect(true);
    UrlBuilder url;
    HeadersBuilder headers;
    core::AuthSpec auth = core::BearerAuth();
    Parser parser;
  };

  explicit ShapeModelLister(Options options) : options_(std::move(options)) {}

  std::vector<ModelEntry> ListModels(const std::string& address,
                                     const std::string& api_key,
                                     http::HttpClient& http) const override;

  std::optional<ListingTarget> Target(const std::string& address) const override;

 private:
  Options options_;
};

const CatalogShape& OllamaCatalogShape();
const CatalogShape& CompatibleCatalogShape();
const CatalogShape& NimCatalogShape();
const CatalogShape& WorkBuddyCatalogShape();

std::optional<ListingTarget> ListingTargetForProduct(const ModelBinding& endpoint);

}  // namespace pu::products

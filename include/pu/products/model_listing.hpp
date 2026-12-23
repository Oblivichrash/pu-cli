// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "pu/core/http_client.hpp"
#include "pu/products/listing.hpp"

namespace pu::products {

struct ModelBinding;

// Reads one product's catalogue: the models it lists, at the shape its route describes.
class ModelLister {
 public:
  virtual ~ModelLister() = default;

  virtual std::vector<ModelEntry> ListModels(const std::string& address,
                                                    const std::string& api_key,
                                       http::HttpClient& http) const = 0;

  virtual std::optional<ListingTarget> Target(const std::string& /*address*/) const {
    return std::nullopt;
  }
};

enum class ListingDetail { kIds, kCaps };

std::string FormatModelList(const std::vector<ModelEntry>& models,
                            std::string_view product,
                            std::string_view address,
                            std::string_view active_model,
                            ListingDetail detail = ListingDetail::kIds);

std::string CapabilityLine(const Capabilities& caps);

class OllamaNativeModelLister final : public ModelLister {
 public:
  explicit OllamaNativeModelLister(
      ReasoningDialect dialect = NoneEffortDialect(true))
      : dialect_(std::move(dialect)) {}

  std::vector<ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                  http::HttpClient& http) const override;

  std::optional<ListingTarget> Target(const std::string& address) const override;

 private:
  ReasoningDialect dialect_;
};

class OpenAICompatibleModelLister final : public ModelLister {
 public:
  explicit OpenAICompatibleModelLister(
      ReasoningDialect dialect = NoneEffortDialect(true))
      : dialect_(std::move(dialect)) {}

  std::vector<ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                  http::HttpClient& http) const override;

  std::optional<ListingTarget> Target(const std::string& address) const override;

 private:
  ReasoningDialect dialect_;
};

class MessagesModelLister final : public ModelLister {
 public:
  explicit MessagesModelLister(
      ReasoningDialect dialect = NoneEffortDialect(true))
      : dialect_(std::move(dialect)) {}

  std::vector<ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                  http::HttpClient& http) const override;

  std::optional<ListingTarget> Target(const std::string& address) const override;

 private:
  ReasoningDialect dialect_;
};

class NimModelLister final : public ModelLister {
 public:
  explicit NimModelLister(
      ReasoningDialect dialect = NoneEffortDialect(false))
      : dialect_(std::move(dialect)) {}

  std::vector<ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                  http::HttpClient& http) const override;

  std::optional<ListingTarget> Target(const std::string& address) const override;

 private:
  ReasoningDialect dialect_;
};

std::optional<ListingTarget> ListingTargetForProduct(const ModelBinding& endpoint);

std::vector<std::string> UnreadCatalogueKeys(const ModelBinding& endpoint,
                                             const std::vector<ModelEntry>& models);

}  // namespace pu::products

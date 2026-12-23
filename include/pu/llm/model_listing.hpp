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

namespace pu {

namespace products {
struct ModelBinding;
}

}  // namespace pu

namespace pu::llm {

// Reads one product's catalogue: the models it lists, at the shape its route describes.
class ModelLister {
 public:
  virtual ~ModelLister() = default;

  virtual std::vector<products::ModelEntry> ListModels(const std::string& address,
                                                    const std::string& api_key,
                                                    http::HttpClient& http) const = 0;

  virtual std::optional<products::ListingTarget> Target(const std::string& /*address*/) const {
    return std::nullopt;
  }
};

enum class ListingDetail { kIds, kCaps };

std::string FormatModelList(const std::vector<products::ModelEntry>& models,
                            std::string_view product,
                            std::string_view address,
                            std::string_view active_model,
                            ListingDetail detail = ListingDetail::kIds);

std::string CapabilityLine(const products::Capabilities& caps);

class OllamaNativeModelLister final : public ModelLister {
 public:
  explicit OllamaNativeModelLister(
      products::ReasoningDialect dialect = products::NoneEffortDialect(true))
      : dialect_(std::move(dialect)) {}

  std::vector<products::ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                          http::HttpClient& http) const override;

  std::optional<products::ListingTarget> Target(const std::string& address) const override;

 private:
  products::ReasoningDialect dialect_;
};

class OpenAICompatibleModelLister final : public ModelLister {
 public:
  explicit OpenAICompatibleModelLister(
      products::ReasoningDialect dialect = products::NoneEffortDialect(true))
      : dialect_(std::move(dialect)) {}

  std::vector<products::ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                          http::HttpClient& http) const override;

  std::optional<products::ListingTarget> Target(const std::string& address) const override;

 private:
  products::ReasoningDialect dialect_;
};

class MessagesModelLister final : public ModelLister {
 public:
  explicit MessagesModelLister(
      products::ReasoningDialect dialect = products::NoneEffortDialect(true))
      : dialect_(std::move(dialect)) {}

  std::vector<products::ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                          http::HttpClient& http) const override;

  std::optional<products::ListingTarget> Target(const std::string& address) const override;

 private:
  products::ReasoningDialect dialect_;
};

std::optional<products::ListingTarget> ListingTargetForProduct(const products::ModelBinding& endpoint);

std::vector<std::string> UnreadCatalogueKeys(const products::ModelBinding& endpoint,
                                             const std::vector<products::ModelEntry>& models);

}  // namespace pu::llm

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "pu/core/http_client.hpp"
#include "pu/model/listing.hpp"

namespace pu {

namespace model {
struct ModelBinding;
}

}  // namespace pu

namespace pu::llm {

// Reads one product's catalogue: the models it lists, at the shape its route describes.
class ModelLister {
 public:
  virtual ~ModelLister() = default;

  virtual std::vector<model::ModelEntry> ListModels(const std::string& address,
                                                    const std::string& api_key,
                                                    http::HttpClient& http) const = 0;

  virtual std::optional<model::ListingTarget> Target(const std::string& /*address*/) const {
    return std::nullopt;
  }
};

enum class ListingDetail { kIds, kCaps };

std::string FormatModelList(const std::vector<model::ModelEntry>& models,
                            std::string_view product,
                            std::string_view address,
                            std::string_view active_model,
                            ListingDetail detail = ListingDetail::kIds);

std::string CapabilityLine(const model::Capabilities& caps);

class OllamaNativeModelLister final : public ModelLister {
 public:
  explicit OllamaNativeModelLister(
      model::ReasoningDialect dialect = model::NoneEffortDialect(true))
      : dialect_(std::move(dialect)) {}

  std::vector<model::ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                          http::HttpClient& http) const override;

  std::optional<model::ListingTarget> Target(const std::string& address) const override;

 private:
  model::ReasoningDialect dialect_;
};

class OpenAICompatibleModelLister final : public ModelLister {
 public:
  explicit OpenAICompatibleModelLister(
      model::ReasoningDialect dialect = model::NoneEffortDialect(true))
      : dialect_(std::move(dialect)) {}

  std::vector<model::ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                          http::HttpClient& http) const override;

  std::optional<model::ListingTarget> Target(const std::string& address) const override;

 private:
  model::ReasoningDialect dialect_;
};

class MessagesModelLister final : public ModelLister {
 public:
  explicit MessagesModelLister(
      model::ReasoningDialect dialect = model::NoneEffortDialect(true))
      : dialect_(std::move(dialect)) {}

  std::vector<model::ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                          http::HttpClient& http) const override;

  std::optional<model::ListingTarget> Target(const std::string& address) const override;

 private:
  model::ReasoningDialect dialect_;
};

std::optional<model::ListingTarget> ListingTargetForProduct(const model::ModelBinding& endpoint);

std::vector<std::string> UnreadCatalogueKeys(const model::ModelBinding& endpoint,
                                             const std::vector<model::ModelEntry>& models);

}  // namespace pu::llm

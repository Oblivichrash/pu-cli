// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/json.hpp>

#include "pu/core/http_client.hpp"
#include "pu/products/reasoning.hpp"

namespace pu::products {

struct Capabilities {
  std::optional<bool> supports_tools;
  std::optional<bool> supports_images;
  std::optional<bool> supports_structured_output;
  std::optional<bool> supports_thinking;
  std::optional<ReasoningSupport> reasoning;
  std::optional<int> max_input_tokens;
  std::string credits;
  std::vector<std::string> modalities_input;
  std::vector<std::string> supported_endpoints;
};

struct ModelEntry {
  std::string id = "";
  Capabilities caps{};
  std::string label = "";
  std::string summary = "";
  boost::json::value raw = nullptr;
};

struct CatalogShape {
  std::string path{};
  std::string container;
  std::string id_key;
  std::string nested{};
  std::string model_type{};
  std::string supports_tools{};
  std::string supports_images{};
  std::string supports_structured_output{};
  std::string supports_thinking{};
  std::string supports_reasoning{};
  std::string only_reasoning{};
  std::string efforts_key{};
  std::string max_input_tokens{};
  std::string context_window{};
  std::string supported_endpoints{};
  std::string credits{};
  std::string name_key{};
  std::vector<std::string> description_keys{};
  std::vector<std::string> excluded_model_types{};
  std::vector<std::string> excluded_endpoints{};
};

struct ListingTarget {
  std::string url;
  CatalogShape shape;
};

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

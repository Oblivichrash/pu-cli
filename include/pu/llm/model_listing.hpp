// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "pu/core/http_client.hpp"
#include "pu/model/listing.hpp"

namespace pu {

namespace model {
struct Endpoint;
}

}  // namespace pu

namespace pu::llm {

inline std::string TencentCatalogUrl(const std::string& address) {
  constexpr std::string_view kVersionSegment = "/v2";
  std::string origin = address;
  if (origin.ends_with(kVersionSegment)) {
    origin.resize(origin.size() - kVersionSegment.size());
  }
  return origin + "/v3/config";
}

}  // namespace pu::llm

namespace pu {

class LLMProvider;

struct ListingTarget {
  std::string url;
  model::CatalogShape shape;
};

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

}  // namespace pu

namespace pu::llm {

enum class ListingDetail { kIds, kCaps };

std::string FormatModelList(const std::vector<model::ModelEntry>& models,
                            std::string_view vendor,
                            std::string_view address,
                            std::string_view active_model,
                            ListingDetail detail = ListingDetail::kIds);

std::string CapabilityLine(const model::Capabilities& caps);

class OllamaModelLister final : public pu::ModelLister {
 public:
  std::vector<model::ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                          http::HttpClient& http) const override;

  std::optional<model::ListingTarget> Target(const std::string& address) const override;
};

class OpenAIModelLister final : public pu::ModelLister {
 public:
  std::vector<model::ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                          http::HttpClient& http) const override;

  std::optional<model::ListingTarget> Target(const std::string& address) const override;
};

class TencentModelLister final : public pu::ModelLister {
 public:
  explicit TencentModelLister(std::vector<std::string> headers = {});

  std::vector<model::ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                          http::HttpClient& http) const override;

  std::optional<model::ListingTarget> Target(const std::string& address) const override;

 private:
  std::vector<std::string> headers_;
};

class AnthropicModelLister final : public pu::ModelLister {
 public:
  std::vector<model::ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                          http::HttpClient& http) const override;

  std::optional<model::ListingTarget> Target(const std::string& address) const override;
};

std::optional<model::ListingTarget> ListingTargetForVendor(const model::Endpoint& endpoint);

std::vector<model::ModelEntry> ReadCatalogue(const std::string& url, const std::string& api_key,
                                             const std::vector<std::string>& headers,
                                             http::HttpClient& http, const model::CatalogShape& shape);

std::vector<std::string> UnreadCatalogueKeys(const model::Endpoint& endpoint,
                                             const std::vector<model::ModelEntry>& models);

}  // namespace pu::llm

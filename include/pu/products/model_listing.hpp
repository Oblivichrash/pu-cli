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
#include "pu/core/auth.hpp"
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

// Internal catalogue shape: describes how one product's model listing is parsed.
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
  core::AuthSpec auth = core::BearerAuth();
};

struct ModelBinding;

// Reads one product's catalogue: the models it lists, at the shape its route describes.
class ModelLister {
 public:
  virtual ~ModelLister() = default;

  virtual std::vector<ModelEntry> ListModels(const std::string& address,
                                             const std::string& api_key,
                                             http::HttpClient& http) const = 0;
};

// Finds one model by id within a product's cached catalogue, or nothing when
// the catalogue is not cached or the model is absent.
std::optional<ModelEntry> FindModel(std::string_view product, std::string_view address,
                                    std::string_view api_key, std::string_view model_id);

enum class ListingDetail { kIds, kCaps };

std::string FormatModelList(const std::vector<ModelEntry>& models,
                            std::string_view product,
                            std::string_view address,
                            std::string_view active_model,
                            ListingDetail detail = ListingDetail::kIds);

// Renders one catalogue entry with every field this build reads, including the
// raw fields nothing consumes yet.
std::string FormatModelEntry(const ModelEntry& model);

std::string CapabilityLine(const Capabilities& caps);

std::vector<std::string> UnreadCatalogueKeys(const ModelBinding& endpoint,
                                             const std::vector<ModelEntry>& models);

}  // namespace pu::products

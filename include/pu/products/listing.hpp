// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/json.hpp>
#include <optional>
#include <string>
#include <vector>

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

}  // namespace pu::products

// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include <boost/json.hpp>
#include <string>
#include <vector>

namespace pu::model {

struct Capabilities {
  bool supports_tools = false;
  bool supports_images = false;
  bool supports_reasoning = false;
  bool only_reasoning = false;
  bool can_disable_thinking = false;
  std::vector<std::string> efforts;
  std::vector<std::string> supported_reasoning_levels;
  std::string default_effort;
  std::vector<std::string> modalities_input;
  int max_input_tokens = 0;
  std::string credits;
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
  std::string supports_tools{};
  std::string supports_images{};
  std::string supports_reasoning{};
  std::string only_reasoning{};
  std::string efforts_key{};
  std::string max_input_tokens{};
  std::string context_window{};
  std::string credits{};
  std::string name_key{};
  std::vector<std::string> description_keys{};
};

struct ListingTarget {
  std::string url;
  CatalogShape shape;
};

}  // namespace pu::model

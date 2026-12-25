// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <memory>
#include <optional>
#include <string>

#include <boost/json.hpp>

#include "pu/core/http_client.hpp"
#include "pu/products/model_binding.hpp"

namespace pu::cli {

enum class ModelShape { kIds, kCaps, kUnread, kEntry, kDescribe };

struct ModelsOptions {
  std::string product;
  std::string model;
  ModelShape shape = ModelShape::kIds;
  std::string entry_id;
  bool verify = false;
};

int RunModels(const ModelsOptions& options, const products::ModelBinding& endpoint,
              http::HttpClient& http, std::shared_ptr<http::HttpClient> shared_http,
              const std::string& config_path, const std::string& agent_name);

}  // namespace pu::cli

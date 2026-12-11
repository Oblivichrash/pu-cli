// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <memory>
#include <optional>
#include <string>

#include <boost/json.hpp>

#include "pu/core/http_client.hpp"
#include "pu/model/endpoint.hpp"
#include "pu/error/exit_code.hpp"

namespace pu::tools {

enum class ModelShape { kIds, kCaps, kUnread, kEntry };

struct ModelsOptions {
  std::string vendor;
  std::string model;
  ModelShape shape = ModelShape::kIds;
  std::string entry_id;
  bool verify = false;
};

ExitCode RunModels(const ModelsOptions& options, const model::Endpoint& endpoint,
                   http::HttpClient& http, std::shared_ptr<http::HttpClient> shared_http,
                   const std::string& config_path, const std::string& agent_name);

}  // namespace pu::tools

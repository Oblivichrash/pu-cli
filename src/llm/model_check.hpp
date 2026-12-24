// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "pu/core/http_client.hpp"
#include "pu/products/model_listing.hpp"

namespace pu::llm {

struct ModelCheck {
  std::string model;
  bool answered = false;
  std::string detail;
};

std::vector<ModelCheck> VerifyModels(const products::ModelBinding& cfg,
                                     const std::vector<products::ModelEntry>& models,
                                     std::shared_ptr<http::HttpClient> http);

}  // namespace pu::llm

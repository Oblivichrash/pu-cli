// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <string>

#include "pu/products/model_binding.hpp"
#include "pu/core/http_client.hpp"

namespace pu::cli {

struct ProbeOptions {
  std::string agent;
  std::string product;
  std::string model;
  std::string prompt;
  std::string out_dir;
  bool save = false;
  bool listing = false;
};

int RunProbe(const ProbeOptions& options, const products::ModelBinding& endpoint,
             http::HttpClient& http);

}  // namespace pu::cli

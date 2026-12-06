// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <string>

#include "pu/model/endpoint.hpp"
#include "pu/core/http_client.hpp"
#include "pu/tools/exit_code.hpp"

namespace pu::tools {

struct ProbeOptions {
  std::string agent;
  std::string vendor;
  std::string model;
  std::string prompt;
  std::string out_dir;
  bool save = false;
  bool listing = false;
};

ExitCode RunProbe(const ProbeOptions& options, const model::Endpoint& endpoint,
                    http::HttpClient& http);

}  // namespace pu::tools

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <optional>
#include <string>

#include "pu/model/endpoint.hpp"

namespace pu::config {

struct SetupChoice {
  model::VendorId vendor = model::VendorId::kOllama;
  model::Protocol protocol = model::Protocol::kChatCompletions;
  std::string address;
  std::string model;
  std::string api_key;
  std::string agent_name = "default";
};

void ValidateSetupChoice(const SetupChoice& choice);

std::string RenderSetupConfig(const SetupChoice& choice);

std::string WriteSetupConfig(const SetupChoice& choice, const std::string& workspace);

}  // namespace pu::config

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <optional>
#include <string>

#include "pu/model/model_binding.hpp"

namespace pu::config {

struct SetupChoice {
  model::ProductId product = model::ProductId::kOllama;
  model::Protocol protocol = model::Protocol::kOllamaNative;
  std::string address;
  std::string model;
  std::string agent_name = "default";
};

void ValidateSetupChoice(const SetupChoice& choice);

std::string RenderSetupConfig(const SetupChoice& choice);

std::string WriteSetupConfig(const SetupChoice& choice, const std::string& workspace);

}  // namespace pu::config

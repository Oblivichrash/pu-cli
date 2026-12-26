// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <optional>
#include <string>

#include "pu/products/model_binding.hpp"

namespace pu::config {

inline constexpr int kDefaultContextWindow = 8192;

struct SetupChoice {
  products::ProductId product = products::ProductId::kOllama;
  products::Protocol protocol = products::Protocol::kOllamaNative;
  std::string address;
  std::string model;
  std::optional<int> context_window;
  std::string agent_name = "default";
};

void ValidateSetupChoice(const SetupChoice& choice);

std::string RenderSetupConfig(const SetupChoice& choice);

std::string WriteSetupConfig(const SetupChoice& choice, const std::string& workspace);

}  // namespace pu::config

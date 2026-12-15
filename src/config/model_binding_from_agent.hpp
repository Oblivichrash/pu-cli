// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>

#include "pu/config/agents.hpp"
#include "pu/model/model_binding.hpp"

namespace pu::config {

model::ModelBinding ModelBindingFromAgent(const std::string& vendor, const std::string& model,
                                const std::string& agent, const config::AgentEntry& entry);

model::ModelBinding ModelBindingFromAgent(const std::string& vendor, const std::string& model,
                                const std::string& agent, const std::string& config_path);

}  // namespace pu::config

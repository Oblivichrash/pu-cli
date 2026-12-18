// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/config/agents.hpp"
#include "pu/core/json.hpp"

#include <string>

namespace pu::config {

AgentEntry ReadAgentEntry(const json::value& value);
std::string ExpandEnvironment(const std::string& input);

}  // namespace pu::config

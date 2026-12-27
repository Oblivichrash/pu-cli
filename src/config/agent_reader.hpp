// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/config/agents.hpp"
#include "pu/core/json.hpp"

#include <string>

namespace pu::config {

AgentEntry ReadAgentEntry(const json::value& value);
TranscriptionPatch ReadTranscriptionPatch(const std::string& config_path,
                                          const std::string& agent_name);
WebSearchPatch ReadWebSearchPatch(const std::string& config_path,
                                  const std::string& agent_name);
void UpdateAgentWebSearch(const std::string& config_path,
                          const WebSearchPatch& patch);
std::string ExpandEnvironment(const std::string& input);

}  // namespace pu::config

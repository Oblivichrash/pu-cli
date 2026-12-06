// SPDX-License-Identifier: GPL-3.0-only

#include "pu/tools/models_command.hpp"

#include "pu/config/agents.hpp"

namespace pu::tools {

AgentsSource ReadAgentsSource(const std::string& config_path, const std::string& agent_name) {
  AgentsSource source;
  source.config_path = config_path;
  source.agent_name = agent_name;
  source.entry = config::FindRawAgentEntry(config_path, agent_name);
  return source;
}

}  // namespace pu::tools

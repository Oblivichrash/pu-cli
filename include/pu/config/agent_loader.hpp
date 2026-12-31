// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "pu/config/agents.hpp"

namespace pu::config {

// Configuration reading extracted from Runtime so that Runtime does not bind
// to a concrete agents.json format. FileAgentLoader is the default
// implementation; Runtime depends on this interface, and the assembler injects it.
// see docs/layout.md
class AgentLoader {
 public:
  virtual ~AgentLoader() = default;

  // Load every agent described by the config file at config_path.
  virtual std::vector<AgentEntry> LoadAgents(const std::filesystem::path& config_path) = 0;

  // Read the agent named name from the config file at config_path.
  virtual AgentEntry ReadAgent(const std::filesystem::path& config_path,
                               const std::string& name) = 0;
};

std::unique_ptr<AgentLoader> MakeFileAgentLoader();

}  // namespace pu::config

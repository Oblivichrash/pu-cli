// SPDX-License-Identifier: GPL-3.0-only
#include "pu/config/agent_loader.hpp"

#include "config/agent_reader.hpp"
#include "pu/config/agents.hpp"
#include "pu/config/error.hpp"

#include <system_error>

namespace pu::config {

class FileAgentLoader : public AgentLoader {
 public:
  std::vector<AgentEntry> LoadAgents(const std::filesystem::path& config_path) override {
    AgentEntry entry = LoadAgentConfig(config_path.string());
    return {std::move(entry)};
  }

  AgentEntry ReadAgent(const std::filesystem::path& config_path,
                       const std::string& name) override {
    AgentEntry entry = LoadAgentConfig(config_path.string());
    if (!name.empty() && entry.name != name) {
      throw std::system_error{
          config::errc::invalid_config,
          "configuration at " + config_path.string() + " describes '" + entry.name +
              "', not requested agent '" + name + "'"};
    }
    return entry;
  }
};

std::unique_ptr<AgentLoader> MakeFileAgentLoader() {
  return std::make_unique<FileAgentLoader>();
}

}  // namespace pu::config

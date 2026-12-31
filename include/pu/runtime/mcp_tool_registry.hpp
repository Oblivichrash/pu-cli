// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <vector>

#include "pu/config/agents.hpp"

namespace pu::mcp {

class McpClient;

}  // namespace pu::mcp

namespace pu {

class Toolbox;

}  // namespace pu

namespace pu::runtime {

// MCP client lifecycle + tool registration, extracted from Runtime so that
// Runtime no longer depends on mcp/client.hpp directly.
// see docs/layout.md
class McpToolRegistry {
 public:
  McpToolRegistry();
  ~McpToolRegistry();

  McpToolRegistry(const McpToolRegistry&) = delete;
  McpToolRegistry& operator=(const McpToolRegistry&) = delete;

  // Disconnect existing clients and connect to the given servers.
  void Reconnect(const std::vector<config::McpServerConfig>& servers);

  // Wire connected clients into toolbox and register their tools.
  void RegisterTools(pu::Toolbox& toolbox, const config::AgentEntry& agent);

  std::vector<std::shared_ptr<mcp::McpClient>> clients() const;

 private:
  std::vector<std::shared_ptr<mcp::McpClient>> clients_;
};

}  // namespace pu::runtime

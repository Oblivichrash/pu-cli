// SPDX-License-Identifier: GPL-3.0-only
#include "pu/runtime/mcp_tool_registry.hpp"

#include "mcp/client.hpp"
#include "tools/toolbox.hpp"

namespace pu::runtime {

McpToolRegistry::McpToolRegistry() = default;
McpToolRegistry::~McpToolRegistry() = default;

void McpToolRegistry::Reconnect(const std::vector<config::McpServerConfig>& servers) {
  mcp::DisconnectMcpServers(clients_);
  clients_ = mcp::ConnectMcpServers(servers);
}

void McpToolRegistry::RegisterTools(Toolbox& toolbox, const config::AgentEntry& agent) {
  toolbox.SetMcpClients(clients_);
  toolbox.RegisterMcpTools(agent);
}

std::vector<std::shared_ptr<mcp::McpClient>> McpToolRegistry::clients() const {
  return clients_;
}

}  // namespace pu::runtime

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <boost/json.hpp>

#include "pu/config/agents.hpp"
#include "pu/llm/llm_types.hpp"
#include "pu/runtime/tool_catalog.hpp"
#include "tools/tool.hpp"

namespace pu::mcp {

class McpClient;

}  // namespace pu::mcp

namespace pu {

class Toolbox : public pu::runtime::ToolCatalog {
 public:
  void Clear();
  bool RegisterTool(std::unique_ptr<Tool> tool);
  std::vector<std::string> ToolNames() const;
  std::vector<ToolDefinition> ToolDefinitions() const;
  std::string ExecuteTool(const std::string& name, const boost::json::value& args,
                          ToolContext& ctx);

  std::vector<Tool*> Tools() const;

  // Toolbox holds no client lifetime: it only references clients long enough
  // to list and call their tools, wired in before registration.
  void SetMcpClients(std::vector<std::shared_ptr<mcp::McpClient>> clients);
  void RegisterMcpTools(const config::AgentEntry& agent);

  void SetCancellationToken(CancellationToken token);

 private:
  static std::string SanitizeToolName(const std::string& name);

  std::unordered_map<std::string, std::unique_ptr<Tool>> tools_;
  std::vector<std::shared_ptr<mcp::McpClient>> mcp_clients_;
};

}  // namespace pu

// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/tool_result.hpp"
#include "mcp/client.hpp"
#include "tools/mcp_tool.hpp"
#include "tools/toolbox.hpp"



#include <spdlog/spdlog.h>

#include <cctype>
#include <filesystem>
#include <iostream>

namespace pu {

namespace {

bool IsAllowedToolNameChar(char c) {
  return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-';
}

}  // namespace

void Toolbox::SetMcpClients(std::vector<std::shared_ptr<mcp::McpClient>> clients) {
  mcp_clients_ = std::move(clients);
}

void Toolbox::SetCancellationToken(CancellationToken token) {
  for (auto& [name, tool] : tools_) tool->SetCancellationToken(token);
}

void Toolbox::RegisterMcpTools(const config::AgentEntry& agent) {
  for (std::size_t i = 0; i < mcp_clients_.size(); ++i) {
    auto client = mcp_clients_[i];
    const std::string& server_name = client->ServerName();

    std::vector<ToolDefinition> tools;
    try {
      tools = client->ListTools();
    } catch (const std::exception& e) {
      spdlog::warn("Skipping MCP server '{}' - {}", server_name, e.what());
      continue;
    }

    for (const auto& t : tools) {
      if (!config::EnablesTool(agent, "mcp." + server_name + "." + t.name)) continue;
      auto mcp_tool = std::make_unique<runtime::McpTool>(client, t, server_name);
      if (!RegisterTool(std::move(mcp_tool))) {
        spdlog::warn("Skipping MCP tool '{}' from '{}' - the server reported no name", t.name,
                     server_name);
        continue;
      }
      spdlog::debug("Registered MCP tool: mcp.{}.{}", server_name, t.name);
    }
  }
}

std::string Toolbox::SanitizeToolName(const std::string& name) {
  std::string result;
  result.reserve(name.size());
  for (char c : name) {
    if (IsAllowedToolNameChar(c)) {
      result.push_back(c);
    } else {
      result.push_back('_');
    }
  }
  return result;
}

void Toolbox::Clear() { tools_.clear(); }

bool Toolbox::RegisterTool(std::unique_ptr<Tool> tool) {
  if (!tool) return false;
  const std::string original_name = tool->Name();
  if (original_name.empty()) return false;

  std::string display_name = SanitizeToolName(original_name);

  if (tools_.find(display_name) != tools_.end()) {
    const std::string base = display_name;
    int suffix = 1;
    while (tools_.find(display_name) != tools_.end()) {
      display_name = base + "_" + std::to_string(suffix++);
    }
  }

  tools_[display_name] = std::move(tool);
  return true;
}

std::vector<std::string> Toolbox::ToolNames() const {
  std::vector<std::string> names;
  names.reserve(tools_.size());
  for (const auto& [display_name, tool] : tools_) names.push_back(display_name);
  return names;
}

std::vector<Tool*> Toolbox::Tools() const {
  std::vector<Tool*> found;
  found.reserve(tools_.size());
  for (const auto& [display_name, tool] : tools_) found.push_back(tool.get());
  return found;
}

std::vector<ToolDefinition> Toolbox::ToolDefinitions() const {
  std::vector<ToolDefinition> defs;
  defs.reserve(tools_.size());
  for (const auto& [display_name, tool] : tools_) {
    ToolDefinition def;
    def.name = display_name;
    def.description = tool->Description();
    def.parameters = tool->ParametersSchema();
    defs.push_back(std::move(def));
  }
  return defs;
}

std::string Toolbox::ExecuteTool(const std::string& name, const boost::json::value& args,
                                 ToolContext& ctx) {
  const auto it = tools_.find(name);
  if (it == tools_.end()) {
    return MakeToolResultJson(false, "", "Tool not found: " + name, -1);
  }

  return it->second->Execute(args, ctx);
}

}  // namespace pu

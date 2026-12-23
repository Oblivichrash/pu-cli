// SPDX-License-Identifier: GPL-3.0-only


#include "cli/cli.hpp"

#include <boost/json.hpp>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "pu/config/agents.hpp"
#include "pu/products/model_binding.hpp"
#include "pu/products/product.hpp"
#include "pu/core/json.hpp"
#include "pu/core/text.hpp"
#include "pu/core/workspace_path.hpp"
#include "tools/paging.hpp"
#include "tools/ask_dir_tool.hpp"
#include "tools/bash.hpp"
#include "tools/edit.hpp"
#include "tools/read_file.hpp"
#include "tools/toolbox.hpp"
#include "tools/write_file.hpp"

#include "cli/cli_status.hpp"

namespace pu::cli {

namespace {

namespace fs = std::filesystem;


std::string ApiKeyState(const products::ModelBinding& endpoint, std::vector<std::string>& warnings) {
  const std::string env_name = std::string(products::ApiKeyEnvFor(endpoint.product));
  if (!endpoint.api_key) {
    if (products::RouteKeyRequired(endpoint.product, endpoint.protocol)) {
      warnings.push_back(env_name + " is not set");
    }
    return "(from " + env_name + ": not set)";
  }
  return "(from " + env_name + ": set, " + std::to_string(endpoint.api_key->size()) +
         " characters)";
}

std::string SandboxState(const config::SecurityPolicy& policy, const fs::path& workspace,
                         std::vector<std::string>& warnings) {
  const fs::path resolved = ResolveWorkspacePath(workspace, policy.sandbox_root);
  std::error_code ec;
  const fs::path canonical = fs::weakly_canonical(resolved, ec);
  if (ec) {
    warnings.push_back("sandbox_root '" + policy.sandbox_root + "' does not resolve: " +
                       ec.message());
    return resolved.string() + " (unresolved)";
  }
  return canonical.string();
}

// The estimate a reader acts on: the definitions' serialized size at roughly four characters
// per token. The mcp servers connect at run time, so their tools are not counted.
std::size_t ToolDefinitionTokens(const config::AgentEntry& entry, const fs::path& workspace) {
  tools::Pager pager;
  Toolbox box;
  const std::string sandbox =
      ResolveWorkspacePath(workspace, entry.security.sandbox_root).string();
  if (config::EnablesTool(entry, "bash"))
    box.RegisterTool(std::make_unique<tools::BashTool>(sandbox, pager));
  if (config::EnablesTool(entry, "write_file"))
    box.RegisterTool(std::make_unique<tools::WriteFileTool>());
  if (config::EnablesTool(entry, "read_file"))
    box.RegisterTool(std::make_unique<tools::ReadFileTool>(pager));
  if (config::EnablesTool(entry, "edit"))
    box.RegisterTool(std::make_unique<tools::EditTool>());
  if (config::EnablesTool(entry, "ask_dir"))
    box.RegisterTool(std::make_unique<tools::AskDirTool>(workspace, entry.delegates, &pager));

  std::size_t chars = 0;
  for (const auto& def : box.ToolDefinitions()) {
    chars += boost::json::serialize(boost::json::value{{"name", def.name},
                                                       {"description", def.description},
                                                       {"parameters", def.parameters}})
                 .size();
  }
  return (chars + 3) / 4;
}

std::string FormatAgent(const config::AgentEntry& entry, const fs::path& workspace,
                        std::vector<std::string>& warnings) {
  std::ostringstream out;
  out << entry.name << "\n";

  if (!entry.description.empty()) out << "  description  " << entry.description << "\n";
  out << "  product      " << products::ProductName(entry.model_binding.product) << "\n";
  out << "  address         " << entry.model_binding.address << "\n";
  out << "  model        " << entry.model_binding.model << "\n";
  out << "  api_key      " << ApiKeyState(entry.model_binding, warnings) << "\n";
  if (entry.model_binding.reasoning.effort) {
    out << "  reasoning    " << products::ReasoningEffortName(*entry.model_binding.reasoning.effort) << "\n";
  } else if (entry.model_binding.reasoning.budget_tokens) {
    out << "  reasoning    " << *entry.model_binding.reasoning.budget_tokens << " tokens\n";
  } else {
    out << "  reasoning    auto\n";
  }
  if (entry.model_binding.max_tokens) {
    out << "  max_tokens   " << *entry.model_binding.max_tokens << "\n";
  }
  if (entry.model_binding.context_window) {
    out << "  context      " << *entry.model_binding.context_window << "\n";
  }
  out << "  sandbox      " << SandboxState(entry.security, workspace, warnings) << "\n";
  if (!entry.security.forbidden_patterns.empty()) {
    out << "  forbids      " << text::JoinQuoted(entry.security.forbidden_patterns) << "\n";
  }
  if (!entry.security.approval_patterns.empty()) {
    out << "  approval     " << text::JoinQuoted(entry.security.approval_patterns)
        << "   (no channel to ask on from the CLI: such a command is refused)\n";
  }
  if (!entry.mcp_servers.empty()) {
    out << "  mcp          "
        << text::Join(entry.mcp_servers, ", ", [](const config::McpServerConfig& server) {
             return server.name + " (" + (server.url.empty() ? server.command : server.url) + ")";
           })
        << "\n";
  }
  out << "  tools        ";
  if (entry.tools.empty()) {
    out << "all builtins and every tool the configured mcp servers serve";
  } else {
    out << text::Join(entry.tools);
  }
  out << " -- about " << ToolDefinitionTokens(entry, workspace)
      << " tokens of definitions on the wire";
  if (!entry.mcp_servers.empty()) {
    out << " (mcp servers connect at run time; their tools are not counted)";
  }
  out << "\n";
  if (!entry.delegates.empty()) {
    out << "  delegates to " << text::Join(entry.delegates) << "\n";
    const bool has_ask_dir =
        entry.tools.empty() ||
        std::find(entry.tools.begin(), entry.tools.end(), "ask_dir") != entry.tools.end();
    if (!has_ask_dir) {
      warnings.push_back(entry.name +
                         " delegates to another agent but its tools leave out ask_dir, so the "
                         "delegation cannot be used");
    }
  }
  if (!entry.source_dir.empty()) out << "  table        " << entry.source_dir.string() << "\n";

  return out.str();
}

}  // namespace

int RunCheck(const std::string& config_path, const std::filesystem::path& workspace_in) {
  const fs::path workspace = workspace_in.empty() ? fs::current_path() : workspace_in;

  std::string path = config_path;
  if (path.empty()) {
    const fs::path local = workspace / ".pu" / "agents.json";
    std::error_code ec;
    if (fs::exists(local, ec)) {
      path = local.string();
    } else if (const char* home = std::getenv("HOME"); home != nullptr) {
      const fs::path user = fs::path(home) / ".pu" / "agents.json";
      if (fs::exists(user, ec)) path = user.string();
    }
  }
  if (path.empty()) {
    std::cerr << "No agents.json found: looked in " << (workspace / ".pu").string()
              << "/ and ~/.pu/.\n";
    return status::kUsage;
  }

  std::cout << "config  " << path << "\n\n";

  config::AgentEntry cfg;
  try {
    cfg = config::LoadAgentConfig(path);
  } catch (const std::exception& e) {
    std::cerr << "cannot load " << path << ": " << e.what() << "\n";
    return status::kUsage;
  }

  std::cout << "workspace  " << workspace.string() << "\n";
  std::cout << "agent      " << cfg.name << "\n\n";

  std::vector<std::string> warnings;
  std::cout << FormatAgent(cfg, workspace, warnings) << "\n";

  const fs::path session_path = workspace / ".pu" / "session.json";
  if (fs::exists(session_path)) {
    std::ifstream file(session_path);
    std::ostringstream text;
    text << file.rdbuf();
    boost::json::value saved;
    try {
      saved = boost::json::parse(text.str());
    } catch (const std::exception&) {
      saved = boost::json::value(boost::json::object{});
    }
    const std::string named =
        saved.is_object() && saved.as_object().contains("session_spec") &&
                saved.at("session_spec").is_object()
            ? json::ValueOrDefault<std::string>(saved.at("session_spec"), "agent_name", "")
            : std::string();
    if (!named.empty()) {
      const bool known = named == cfg.name;
      std::cout << "session  " << session_path.string() << "\n";
      if (known) {
        std::cout << "  names  " << named << "\n\n";
      } else {
        std::cout << "  names  " << named << ", which this file does not configure\n";
        std::cout << "  configured: " << cfg.name << "\n\n";
      }
    }
  }

  std::vector<std::string> errors;
  for (const std::string& target : cfg.delegates) {
    if (target == cfg.name) errors.push_back(cfg.name + " delegates to itself");
  }
  if (!errors.empty()) {
    std::cout << "delegation\n";
    for (const std::string& error : errors) std::cout << "  " << error << "\n";
    std::cout << "\n";
  }

  if (!warnings.empty()) {
    std::cout << "warnings\n";
    for (const std::string& warning : warnings) std::cout << "  " << warning << "\n";
  }

  if (!errors.empty()) return status::kUsage;
  return status::kOk;
}

}  // namespace pu::cli

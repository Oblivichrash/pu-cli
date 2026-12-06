// SPDX-License-Identifier: GPL-3.0-only


#include "pu/app/cli.hpp"

#include <boost/json.hpp>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "pu/config/agents.hpp"
#include "pu/model/endpoint.hpp"
#include "pu/model/vendor.hpp"
#include "pu/core/json.hpp"
#include "pu/core/text.hpp"
#include "pu/core/workspace_path.hpp"

namespace pu::cli {

namespace {

namespace fs = std::filesystem;


void WarnIgnoredKeys(const boost::json::object& object, const std::set<std::string>& read,
                     const std::string& where, std::vector<std::string>& warnings) {
  for (const auto& [key, value] : object) {
    (void)value;
    if (read.count(std::string(key)) == 0) {
      warnings.push_back("field '" + std::string(key) + "' in " + where +
                         " is not read by this build");
    }
  }
}

std::string ApiKeyState(const model::Endpoint& endpoint, const boost::json::value& raw_endpoint,
                        std::vector<std::string>& warnings) {
  if (!endpoint.api_key) return "(none)";
  if (endpoint.api_key->empty()) {
    const std::string declared = json::ValueOrDefault<std::string>(raw_endpoint, "api_key", "");
    const std::string detail =
        declared.empty() ? std::string() : " (declared as " + declared + "; is the variable set?)";
    warnings.push_back("api_key in this endpoint resolves to empty" + detail);
    return "(empty)";
  }
  return "(set, " + std::to_string(endpoint.api_key->size()) + " characters)";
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

std::string FormatAgent(const config::AgentEntry& entry, const boost::json::value* raw,
                        const fs::path& workspace, std::vector<std::string>& warnings) {
  const boost::json::object* raw_agent = raw == nullptr ? nullptr : raw->if_object();
  std::ostringstream out;
  out << entry.name << "\n";

  if (!entry.description.empty()) out << "  description  " << entry.description << "\n";
  out << "  vendor      " << model::VendorName(entry.endpoint.vendor) << "\n";
  out << "  address         " << entry.endpoint.address;
  if (raw_agent != nullptr && raw_agent->contains("endpoint")) {
    const boost::json::value& raw_endpoint = raw_agent->at("endpoint");
    const std::string declared = json::ValueOrDefault<std::string>(raw_endpoint, "address", "");
    if (declared.empty()) out << "   (default for this vendor)";
    else if (declared != entry.endpoint.address) out << "   (from " << declared << ")";
  }
  out << "\n";
  out << "  model        " << entry.endpoint.model << "\n";
  if (raw_agent != nullptr && raw_agent->contains("endpoint")) {
    out << "  api_key      " << ApiKeyState(entry.endpoint, raw_agent->at("endpoint"), warnings)
        << "\n";
  } else {
    out << "  api_key      "
        << (entry.endpoint.api_key ? "(set, " + std::to_string(entry.endpoint.api_key->size()) +
                                        " characters)"
                                  : "(none)")
        << "\n";
  }
  if (const std::string level = entry.endpoint.Thinking(); !level.empty()) {
    out << "  thinking     " << level << "\n";
  }
  if (const int budget = entry.endpoint.ThinkingBudget(); budget > 0) {
    out << "  budget       " << budget << "\n";
  }
  if (entry.endpoint.max_tokens) {
    out << "  max_tokens   " << *entry.endpoint.max_tokens << "\n";
  }
  if (entry.endpoint.context_window) {
    out << "  context      " << *entry.endpoint.context_window << "\n";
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
    out << "all builtin (bash, write_file, ask_dir)\n";
  } else {
    out << text::Join(entry.tools) << "\n";
  }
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

  if (raw_agent != nullptr) WarnIgnoredKeys(*raw_agent, config::ReadAgentKeys(), entry.name,
                                            warnings);
  if (raw_agent != nullptr && raw_agent->contains("endpoint") &&
      raw_agent->at("endpoint").is_object()) {
    WarnIgnoredKeys(raw_agent->at("endpoint").as_object(), config::ReadEndpointKeys(),
                    entry.name + ".endpoint", warnings);
  }
  if (raw_agent != nullptr && raw_agent->contains("security") &&
      raw_agent->at("security").is_object()) {
    WarnIgnoredKeys(raw_agent->at("security").as_object(), config::ReadSecurityKeys(),
                    entry.name + ".security", warnings);
  }
  if (raw_agent != nullptr && raw_agent->contains("paging") &&
      raw_agent->at("paging").is_object()) {
    WarnIgnoredKeys(raw_agent->at("paging").as_object(), config::ReadPagingKeys(),
                    entry.name + ".paging", warnings);
  }
  if (raw_agent != nullptr && raw_agent->contains("mcp_servers") &&
      raw_agent->at("mcp_servers").is_array()) {
    const boost::json::array& servers = raw_agent->at("mcp_servers").as_array();
    for (std::size_t i = 0; i < servers.size(); ++i) {
      if (!servers[i].is_object()) continue;
      WarnIgnoredKeys(servers[i].as_object(), config::ReadMcpServerKeys(),
                      entry.name + ".mcp_servers[" + std::to_string(i) + "]", warnings);
    }
  }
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
    return static_cast<int>(ExitCode::kUsage);
  }

  std::cout << "config  " << path << "\n\n";

  config::AgentEntry cfg;
  try {
    cfg = config::LoadAgentConfig(path);
  } catch (const std::exception& e) {
    std::cerr << "cannot load " << path << ": " << e.what() << "\n";
    return static_cast<int>(ExitCode::kUsage);
  }

  std::cout << "workspace  " << workspace.string() << "\n";
  std::cout << "agent      " << cfg.name << "\n\n";

  const boost::json::value root = [&] {
    std::ifstream file(path);
    std::ostringstream text;
    text << file.rdbuf();
    try {
      return boost::json::parse(text.str());
    } catch (const std::exception&) {
      return boost::json::value(boost::json::object{});
    }
  }();
  std::vector<std::string> warnings;
  std::cout << FormatAgent(cfg, root.is_object() ? &root : nullptr, workspace, warnings) << "\n";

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

  if (!errors.empty()) return static_cast<int>(ExitCode::kUsage);
  return static_cast<int>(ExitCode::kOk);
}

}  // namespace pu::cli

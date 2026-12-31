// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/config/agent_loader.hpp"
#include "pu/config/agents.hpp"
#include "pu/products/profile.hpp"
#include "pu/runtime/runtime.hpp"
#include "tools/paging.hpp"

#include <chrono>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

// Forward declarations: collaborators are owned through unique_ptr/shared_ptr,
// so only declarations are needed here. Their complete types are pulled in by
// runtime.cpp where Impl is constructed and destroyed.
namespace pu {

class AgentManager;
class CommandRouter;
class Executor;
class Session;
class SessionStore;
class Toolbox;

namespace http {

class HttpClient;

}  // namespace http

namespace mcp {

class McpClient;

}  // namespace mcp

namespace products {

class RouteAdapter;

}  // namespace products

namespace runtime {

class McpToolRegistry;

}  // namespace runtime

namespace tools {

class Pager;

}  // namespace tools

}  // namespace pu

namespace pu {

struct Runtime::Impl {
  bool is_initialized = false;
  std::unique_ptr<AgentManager> agent_manager;
  std::unique_ptr<CommandRouter> command_router;
  std::shared_ptr<pu::http::HttpClient> http_client;
  std::unique_ptr<Toolbox> toolbox;
  std::unique_ptr<Executor> executor;
  tools::Pager pager;
  std::filesystem::path workspace_root;

  bool delegated = false;
  bool ephemeral = false;
  CancellationToken turn_cancel;
  std::chrono::steady_clock::time_point turn_deadline{};  // zero: no deadline
  std::shared_ptr<Session> current_session;
  std::unique_ptr<SessionStore> session_store;
  std::unique_ptr<config::AgentLoader> agent_loader;
  mutable std::mutex overrides_mutex;

  std::string default_agent_override;
  std::string config_path;
  Runtime::Options options;

  std::function<void(Toolbox&, runtime::ToolboxContext&, const config::AgentEntry&)>
      builtin_tool_registrar_;
  std::unique_ptr<runtime::McpToolRegistry> mcp_tool_registry;

  mutable std::mutex profile_mutex;
  mutable std::optional<products::ModelProfile> profile;
  mutable std::string profile_key;
};

}  // namespace pu

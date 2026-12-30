// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/runtime/command_router.hpp"
#include "pu/runtime/runtime.hpp"

#include <chrono>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "pu/config/agent_manager.hpp"
#include "pu/config/agents.hpp"
#include "pu/core/http_client.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/runtime/executor.hpp"
#include "pu/llm/protocol_spec.hpp"
#include "pu/session/session_store.hpp"
#include "pu/products/product.hpp"
#include "pu/products/route_adapter.hpp"
#include "pu/session/session.hpp"
#include "mcp/client.hpp"
#include "tools/ask_dir_tool.hpp"
#include "tools/bash.hpp"
#include "tools/edit.hpp"
#include "tools/paging.hpp"
#include "tools/read_file.hpp"
#include "tools/toolbox.hpp"
#include "tools/voice/voice_tool.hpp"
#include "tools/web_search/web_search.hpp"
#include "tools/mcp_tool.hpp"
#include "core/beast_http_client.hpp"
#include "core/logging.hpp"
#include "core/platform.hpp"
#include "core/text.hpp"
#include "config/agent_reader.hpp"

namespace pu {

struct Runtime::Impl {
  bool is_initialized = false;
  std::unique_ptr<AgentManager> agent_manager;
  std::unique_ptr<CommandRouter> command_router;
  std::shared_ptr<pu::http::HttpClient> http_client;
  Toolbox toolbox;
  std::unique_ptr<Executor> executor;
  tools::Pager pager;
  std::filesystem::path workspace_root;

  bool delegated = false;
  bool ephemeral = false;
  CancellationToken turn_cancel;
  std::chrono::steady_clock::time_point turn_deadline{};  // zero: no deadline
  std::shared_ptr<Session> current_session;
  std::unique_ptr<SessionStore> session_store;
  mutable std::mutex overrides_mutex;

  std::string default_agent_override;
  std::string config_path;
  Runtime::Options options;

  std::vector<std::shared_ptr<mcp::McpClient>> mcp_clients;

  mutable std::mutex profile_mutex;
  mutable std::optional<products::ModelProfile> profile;
  mutable std::string profile_key;
};

}  // namespace pu

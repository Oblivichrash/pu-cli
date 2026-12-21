// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/core/cancellation.hpp"
#include <boost/asio.hpp>
#include <cassert>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "pu/config/agent_manager.hpp"
#include "pu/config/agents.hpp"

#include "pu/core/http_client.hpp"
#include "pu/runtime/executor.hpp"
#include "pu/mcp/client.hpp"
#include "pu/runtime/command_router.hpp"
#include "pu/products/profile.hpp"
#include "pu/tools/paging.hpp"
#include "pu/session/session.hpp"
#include "pu/tools/toolbox.hpp"

namespace pu {

class Runtime {
 public:
  Runtime() = default;
  ~Runtime() = default;

  Runtime(const Runtime&) = delete;
  Runtime& operator=(const Runtime&) = delete;

  struct Options {
    std::filesystem::path workspace_root;
    std::string config_path;
    std::string default_agent;
    CancellationToken cancel_token = CancellationToken::None();
    std::chrono::steady_clock::time_point deadline{};
    bool ephemeral = false;
    bool delegated = false;
  };

  explicit Runtime(Options options) : options_(std::move(options)) {
    workspace_root_ = options_.workspace_root;
    ephemeral_ = options_.ephemeral;
    delegated_ = options_.delegated;
    default_agent_override_ = options_.default_agent;
    turn_cancel_ = options_.cancel_token;
    turn_deadline_ = options_.deadline;
    config_path_ = options_.config_path;
  }

  void SetWorkspaceRoot(std::filesystem::path root) { workspace_root_ = std::move(root); }

  void SetEphemeral(bool ephemeral = true) { ephemeral_ = ephemeral; }

  void Initialize(const std::string& config_path = "");

  DelegationResult Delegate(const Delegation& request);
  void Shutdown();

  struct Attachment {
    BlockKind kind = BlockKind::kImage;
    std::string media_type;
    std::string name;
    std::string bytes;
  };

  // Blocking adapter over ProcessInputAsync for callers without an io_context.
  ExecutionResult ProcessInput(
      const std::string& input, CancellationToken cancel_token = CancellationToken::None(),
      OutputCallback output_callback = nullptr, CancellationToken command_stop_token = CancellationToken::None(),
      std::vector<Attachment> attachments = {}, bool commands = true);

  // Coroutine entry point: suspends at provider and tool I/O points without
  // blocking the current thread. The caller provides io_context.
  boost::asio::awaitable<ExecutionResult> ProcessInputAsync(
      const std::string& input, boost::asio::io_context& ioc,
      CancellationToken cancel_token = CancellationToken::None(),
      OutputCallback output_callback = nullptr,
      CancellationToken command_stop_token = CancellationToken::None(),
      std::vector<Attachment> attachments = {},
      bool commands = true);

  bool StopRequested() const;

  void SetDefaultAgent(const std::string& agent_name);
  void SwitchAgent(const config::AgentEntry& new_agent);
  void SwitchModelBinding(const products::ModelBinding& endpoint);

  std::filesystem::path WorkspaceRoot() const { return workspace_root_; }
  const std::string& ConfigPath() const { return config_path_; }

  const config::SecurityPolicy* SecurityPolicy() const;

  Toolbox& Tools() {
    assert(is_initialized_ && "Initialize() must run before any toolbox query");
    return toolbox_;
  }

  void EnableApprovalGate() {
    assert(is_initialized_ && "Initialize() must run before any product");
    executor_->EnableApprovalGate();
  }
  void SetOnApprovalAsk(std::function<void(const std::string&)> cb) {
    executor_->SetOnApprovalAsk(std::move(cb));
  }
  void ResolveApproval(bool allow, std::string note) {
    executor_->ResolveApproval(allow, std::move(note));
  }
  void AbandonApproval() { executor_->AbandonApproval(); }

  AgentManager& Agents() {
    assert(agent_manager_ && "Initialize() must run before any agent query");
    return *agent_manager_;
  }
  const AgentManager& Agents() const {
    assert(agent_manager_ && "Initialize() must run before any agent query");
    return *agent_manager_;
  }
  pu::http::HttpClient& Http() {
    assert(is_initialized_ && "Initialize() must run before any HTTP call");
    return *http_client_;
  }
  std::shared_ptr<pu::http::HttpClient> SharedHttp() {
    assert(is_initialized_ && "Initialize() must run before any HTTP call");
    return http_client_;
  }
  std::shared_ptr<Session> DefaultSession();

  const config::AgentEntry& ActiveAgent() const;

  bool RewindBefore(size_t turn);

  products::ModelBinding CurrentModelBinding() const;

  std::optional<products::ReasoningEffort> CurrentReasoningEffort() const;
  std::optional<int> CurrentReasoningBudget() const;
  int ContextWindow() const;
  // What the catalogue says about the model in force: the entry named by the binding,
  // read from the product's catalogue when it can be reached, and all-unstated when it
  // cannot. Cached for the binding it was read for.
  const products::ModelProfile& CurrentProfile() const;
  std::optional<products::ReasoningEffort> ReasoningEffortOverride() const;
  std::optional<int> ReasoningBudgetOverride() const;

  void SetReasoningEffort(std::optional<products::ReasoningEffort> effort);
  void SetReasoningBudget(std::optional<int> budget_tokens);

  session::Overrides Overrides() const;
  std::vector<session::SettingView> Settings() const;
  void SetSetting(const std::string& name, const boost::json::value& raw);
  void ClearSettings();

 private:
  products::ModelBinding ConfiguredModelBinding() const;
  void Activate(const config::AgentEntry& agent);
  void RebuildToolbox(const config::AgentEntry& agent);
  void SaveCurrentSession();
  void RegisterBuiltinTools(const config::AgentEntry& agent);
  void RegisterMcpTools(const config::AgentEntry& agent);

  bool is_initialized_ = false;
  std::unique_ptr<AgentManager> agent_manager_;
  std::unique_ptr<CommandRouter> command_router_;
  std::shared_ptr<pu::http::HttpClient> http_client_;
  Toolbox toolbox_;
  std::unique_ptr<Executor> executor_;
  tools::Pager pager_;
  std::filesystem::path workspace_root_;

 public:
  tools::Pager& Pager() { return pager_; }

 private:
  bool delegated_ = false;
  bool ephemeral_ = false;
  CancellationToken turn_cancel_;
  std::chrono::steady_clock::time_point turn_deadline_{};  // zero: no deadline
  std::shared_ptr<Session> current_session_;
  mutable std::mutex overrides_mutex_;

  std::string default_agent_override_;
  std::string config_path_;
  Options options_;

  std::vector<std::shared_ptr<mcp::McpClient>> mcp_clients_;

  mutable std::mutex profile_mutex_;
  mutable std::optional<products::ModelProfile> profile_;
  mutable std::string profile_key_;
};

}  // namespace pu

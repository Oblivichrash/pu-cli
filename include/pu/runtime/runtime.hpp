// SPDX-License-Identifier: GPL-3.0-only
#pragma once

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
#include "pu/core/base.hpp"
#include "pu/core/http_client.hpp"
#include "pu/runtime/executor.hpp"
#include "pu/mcp/client.hpp"
#include "pu/runtime/command_router.hpp"
#include "pu/agent_tools/delegation.hpp"
#include "pu/paging/paging.hpp"
#include "pu/session/session.hpp"
#include "pu/agent_tools/toolbox.hpp"

namespace pu {

class Runtime {
 public:
  Runtime() = default;
  ~Runtime() = default;

  Runtime(const Runtime&) = delete;
  Runtime& operator=(const Runtime&) = delete;

  // The directory whose `.pu/` this runtime reads and writes. Set before Initialize, which is
  // where the agents table, the session and the sandbox are all read.
  void SetWorkspaceRoot(std::filesystem::path root) { workspace_root_ = std::move(root); }

  // No memory: Initialize loads no session and every save is a no-op. `pu ask` and the
  // delegated turn. A remembered conversation is what `chat` and `serve` are for.
  void SetEphemeral(bool ephemeral = true) { ephemeral_ = ephemeral; }

  void Initialize(const std::string& config_path = "");

  DelegationResult Delegate(const Delegation& request);
  void Shutdown();

  // A prompt and its attachments are one message, so they travel together: splitting them
  // would ask two questions. The bytes land in the pager, and the block names its id.
  struct Attachment {
    BlockKind kind = BlockKind::kImage;
    std::string media_type;
    std::string name;
    std::string bytes;
  };

  // What a leading `/` means: a command in a conversation, an ordinary character in a
  // one-shot prompt, where asking about a path is normal and there is no other way to say it.
  ExecutionResult ProcessInput(
      const std::string& input, CancelToken cancel_token = nullptr,
      TokenCallback content_callback = nullptr,
      ToolCallbacks tool_callbacks = {},
      TokenCallback reasoning_callback = nullptr,
      CancelToken command_stop_token = nullptr,
      std::vector<Attachment> attachments = {}, bool commands = true);

  // Folds the caller's token, shutdown and the clock into one answer, so no round asks three
  // times.
  bool StopRequested() const;

  // For a delegated turn: which agent answers. Not a workspace setting -- the child runtime
  // exists for this one question and is discarded, so nothing it chose outlives it. A command
  // line has no equivalent, because the file names one agent and there is no second to name.
  void SetDefaultAgent(const std::string& agent_name);
  void SwitchAgent(const config::AgentEntry& new_agent);
  void SwitchEndpoint(const model::Endpoint& endpoint);

  std::filesystem::path WorkspaceRoot() const { return workspace_root_; }
  const std::string& ConfigPath() const { return config_path_; }

  Toolbox& Tools() {
    assert(is_initialized_ && "Initialize() must run before any toolbox query");
    return toolbox_;
  }

  // Words typed while a turn runs: carried to the model at the next tool boundary.
  void SetUserNote(std::string note) {
    assert(is_initialized_ && "Initialize() must run before any note");
    executor_->SetUserNote(std::move(note));
  }

  // Ask fires on the turn thread when a command matches the policy; Resolve answers it from
  // the serve thread.
  void EnableApprovalGate() {
    assert(is_initialized_ && "Initialize() must run before any vendor");
    executor_->EnableApprovalGate();
  }
  void SetOnApprovalAsk(std::function<void(const std::string&)> cb) {
    executor_->SetOnApprovalAsk(std::move(cb));
  }
  void ResolveApproval(bool allow, std::string note) {
    executor_->ResolveApproval(allow, std::move(note));
  }
  // Called when the surface that was asked goes away, so the turn stops waiting for an answer
  // that cannot come.
  void AbandonApproval() { executor_->AbandonApproval(); }

  AgentManager& Agents() {
    assert(agent_manager_ && "Initialize() must run before any agent query");
    return *agent_manager_;
  }
  // Const too: the summary a surface prints is a read.
  const AgentManager& Agents() const {
    assert(agent_manager_ && "Initialize() must run before any agent query");
    return *agent_manager_;
  }
  pu::http::HttpClient& Http() {
    assert(is_initialized_ && "Initialize() must run before any HTTP call");
    return *http_client_;
  }
  // For a collaborator that outlives the call, as a per-model provider does.
  std::shared_ptr<pu::http::HttpClient> SharedHttp() {
    assert(is_initialized_ && "Initialize() must run before any HTTP call");
    return http_client_;
  }
  std::shared_ptr<Session> DefaultSession();

  const config::AgentEntry& ActiveAgent() const;

  bool RewindBefore(size_t turn);

  model::Endpoint CurrentEndpoint() const;

  ThinkingLevel CurrentThinkingLevel() const;
  // The active model's `context_window`, or `0` when it names none. Never read over the
  // network: the session's lock is held here, and a catalogue read would stall every other
  // request behind the vendor's thirty-second budget. `pu check --caps` prints the value.
  // Advisory — nothing is trimmed or refused for outgrowing it.
  int ContextWindow() const;
  std::optional<ThinkingLevel> ThinkingOverride() const;
  void SetThinkingLevel(std::optional<ThinkingLevel> level);

  // The overrides, and what is in force once they are applied. Copied because a request
  // thread sets them while a turn reads them.
  session::Overrides Overrides() const;
  std::vector<session::SettingView> Settings() const;
  // `null` clears; anything else is checked against its row.
  void SetSetting(const std::string& name, const boost::json::value& raw);
  void ClearSettings();

 private:
  model::Endpoint ConfiguredEndpoint() const;
  // The budget the agent names, pushed into the executor after an override or a switch.
  void Activate(const config::AgentEntry& agent);
  void RebuildToolbox(const config::AgentEntry& agent);
  void SaveCurrentSession();
  void RegisterBuiltinTools(const config::AgentEntry& agent);
  void RegisterMcpTools();

  bool is_initialized_ = false;
  std::unique_ptr<AgentManager> agent_manager_;
  std::unique_ptr<CommandRouter> command_router_;
  // Shared so the TLS context, built from the OS store, outlives a single turn.
  std::shared_ptr<pu::http::HttpClient> http_client_;
  Toolbox toolbox_;
  std::unique_ptr<Executor> executor_;
  // Beside the toolbox rather than inside it: a model switch rebuilds the tools, and a page
  // the model was told it could read again must survive that.
  paging::Pager pager_;
  std::filesystem::path workspace_root_;

 public:
  // For `/api/attachment`, the only caller outside this class: the pager is what knows
  // whether the buffer is still there.
  paging::Pager& Pager() { return pager_; }

 private:
  // A delegated runtime registers no `ask_dir`, so a chain stops here rather than at a depth
  // counter somebody has to carry.
  bool delegated_ = false;
  bool ephemeral_ = false;
  // For a delegated turn: the asking turn's token and clock, folded by StopRequested(). Both
  // empty for an ordinary turn, whose caller passes its token to ProcessInput directly.
  CancelToken turn_cancel_;
  std::chrono::steady_clock::time_point turn_deadline_{};  // zero: no deadline
  std::shared_ptr<Session> current_session_;
  // Guards the overrides: a serve request sets them on one thread while a turn reads them.
  mutable std::mutex overrides_mutex_;

  // Which agent a delegated child answers as. Empty: the file's own.
  std::string default_agent_override_;
  std::string config_path_;

  std::vector<std::shared_ptr<mcp::McpClient>> mcp_clients_;
};

}  // namespace pu

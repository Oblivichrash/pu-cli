// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/core/cancellation.hpp"
#include <boost/asio/awaitable.hpp>
#include <boost/asio/io_context.hpp>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/json.hpp>

#include "pu/config/agent_manager.hpp"
#include "pu/config/agents.hpp"

#include "pu/core/http_client.hpp"
#include "pu/runtime/executor.hpp"
#include "pu/runtime/command_router.hpp"
#include "pu/products/profile.hpp"
#include "pu/session/session.hpp"

namespace pu {

class Runtime {
 public:
  Runtime();
  ~Runtime();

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

  explicit Runtime(Options options);

  void SetWorkspaceRoot(std::filesystem::path root);
  void SetEphemeral(bool ephemeral = true);

  void Initialize(const std::string& config_path = "");

  DelegationResult Delegate(const Delegation& request);
  void Shutdown();

  struct Attachment {
    BlockKind kind = BlockKind::kImage;
    std::string media_type;
    std::string name;
    std::string bytes;
  };

  struct PayloadView {
    std::string media_type;
    std::string name;
    std::string bytes;
  };

  struct ToolView {
    std::string name;
    std::string description;
    boost::json::value parameters;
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

  std::filesystem::path WorkspaceRoot() const;
  const std::string& ConfigPath() const;

  const config::SecurityPolicy* SecurityPolicy() const;

  std::vector<std::string> ToolNames() const;
  std::vector<ToolView> ToolViews() const;
  std::string ExecuteTool(const std::string& name, const boost::json::value& args,
                          ToolContext& ctx);

  std::optional<PayloadView> FindPayload(std::string_view id) const;
  std::string AttachPayload(std::string bytes, std::string media_type, std::string name);
  std::size_t PayloadBound(std::string_view media_type) const;

  void EnableApprovalGate();
  void SetOnApprovalAsk(std::function<void(const std::string&)> cb);
  void ResolveApproval(bool allow, std::string note);
  void AbandonApproval();

  AgentManager& Agents();
  const AgentManager& Agents() const;
  pu::http::HttpClient& Http();
  std::shared_ptr<pu::http::HttpClient> SharedHttp();
  std::shared_ptr<Session> DefaultSession();

  const config::AgentEntry& ActiveAgent() const;

  bool RewindBefore(size_t turn);

  products::ModelBinding CurrentModelBinding() const;
  const config::TranscriptionConfig& CurrentTranscription() const;
  config::TranscriptionPatch CurrentTranscriptionPatch() const;
  void SetTranscription(const config::TranscriptionPatch& patch);

  const config::WebSearchConfig& CurrentWebSearch() const;
  config::WebSearchPatch CurrentWebSearchPatch() const;
  void SetWebSearch(const config::WebSearchPatch& patch);

  std::optional<products::ReasoningEffort> CurrentReasoningEffort() const;
  std::optional<int> CurrentReasoningBudget() const;
  std::optional<int> ContextWindow() const;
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

  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace pu

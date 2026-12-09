// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

#include "pu/core/cancel.hpp"
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <boost/json.hpp>

#include "pu/config/agents.hpp"

#include "pu/llm/llm_provider.hpp"
#include "pu/session/request.hpp"
#include "pu/session/session.hpp"
#include "pu/agent_tools/toolbox.hpp"

namespace pu {

struct ToolCallbacks {
  std::function<void(const std::string& id, const std::string& name,
                     const boost::json::value& args)>
      on_start;
  std::function<void(const std::string& id, const std::string& name,
                     const boost::json::value& args, const std::string& output,
                     const std::string& error, const boost::json::value& page)>
      on_end;
};

enum class TurnOutcome {
  kCompleted,
  kFailed,
};

enum class ProviderOutcome {
  kReplied,
  kFailed,
  kStopped,
  kAbandoned,
};

struct ProviderCall {
  ChatResult reply;
  ProviderOutcome outcome = ProviderOutcome::kReplied;
};

struct ExecutionResult {
  std::string content;
  bool was_streamed = false;
  int tool_call_count = 0;
  std::optional<TokenUsage> usage;
  int rounds = 0;
  std::string notice;
  std::string model;
  TurnOutcome outcome = TurnOutcome::kCompleted;
  bool has_error = false;
  std::string error_message;
  // What the failure was, so a boundary can answer with a status without reading the message.
  std::error_code error_code;
  int blocked_tool_calls = 0;
  int unaskable_tool_calls = 0;
  bool only_blocked_calls = false;
  bool only_unaskable_calls = false;
  bool was_command = false;
  // The final assistant message is already in the conversation, so the caller does not
  // append it again from result.content alone.
  bool assistant_appended = false;
};

class Executor {
 public:

  Executor();

  void SetSecurityPolicy(const config::SecurityPolicy& policy);

  void SetSystemPrompt(std::string prompt) { system_prompt_ = std::move(prompt); }

  void SetContextWindow(int tokens) { context_window_ = tokens; }

  void SetAgentIdentity(std::string name, std::string description) {
    agent_name_ = std::move(name);
    agent_description_ = std::move(description);
  }

  void SetUserNote(std::string note) { user_note_ = std::move(note); }

  void SetStopCheck(std::function<bool()> check) { stop_check_ = std::move(check); }

  void EnableApprovalGate() { approval_asks_ = true; }
  void SetOnApprovalAsk(std::function<void(const std::string& command)> cb) {
    on_approval_ask = std::move(cb);
  }
  void ResolveApproval(bool allow, std::string note) {
    {
      std::lock_guard<std::mutex> lock(approval_mtx_);
      approval_allowed_ = allow;
      approval_answer_note_ = std::move(note);
      approval_answered_ = true;
    }
    approval_cv_.notify_all();
  }

  void AbandonApproval();

  struct Turn {
    LLMProvider* provider = nullptr;
    Toolbox* toolbox = nullptr;
    TokenCallback content_callback = nullptr;
    ToolCallbacks tool_callbacks = {};
    TokenCallback reasoning_callback = nullptr;
    CancelToken cancel_token = nullptr;
    CancelToken command_stop_token = nullptr;
    Continuation* continuation = nullptr;
    std::string endpoint_fingerprint = "";
  };

  ExecutionResult Execute(const std::string& input, Conversation& conversation, Turn turn,
                          std::vector<ContentBlock> attachments = {});

  std::string BuildStaticSystemContext() const;
  void AddToolSpending(ExecutionResult& result) const;

 private:
  ExecutionResult RunToolLoop(Conversation& conversation, const Turn& turn);

  ProviderCall CallProvider(Conversation& conversation, const Turn& turn, ExecutionResult& result);

  void RunToolCalls(Conversation& conversation, const Turn& turn,
                    const std::vector<ToolCall>& calls, ExecutionResult& result);

  void AppendAssistantTurn(Conversation& conversation, const ChatResult& chat_result) const;

  ToolContext BuildToolContext(const Turn& turn);

  void ProbeStaticEnvironment();

  bool AskApproval(const std::string& command, std::string& note);

  std::string user_note_;

  bool approval_asks_ = false;
  std::function<void(const std::string&)> on_approval_ask;
  std::mutex approval_mtx_;
  std::condition_variable approval_cv_;
  bool approval_answered_ = false;
  bool approval_abandoned_ = false;
  bool approval_allowed_ = false;
  std::string approval_answer_note_;

  std::optional<config::SecurityPolicy> security_policy_;
  std::string system_prompt_;
  std::string agent_name_;
  std::string agent_description_;
  ToolContext::Spending spent_by_tools_;
  int next_tool_call_id_ = 0;

  int context_window_ = 0;

  std::function<bool()> stop_check_;

  ToolContext::Control control_;
  ToolContext::Approval approval_;

  struct StaticEnvInfo {
    std::string os_name;
    std::string kernel_version;
    bool probed = false;
  };
  StaticEnvInfo static_env_info_;
};

}  // namespace pu

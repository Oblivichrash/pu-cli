// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <chrono>
#include <cstdint>
#include <system_error>

#include "pu/core/cancel.hpp"
#include <boost/asio.hpp>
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
#include "pu/products/profile.hpp"

#include "pu/llm/llm_provider.hpp"
#include "pu/session/request.hpp"
#include "pu/session/session.hpp"
#include "pu/tools/toolbox.hpp"

namespace pu {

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

struct ToolCallTiming {
  std::string id;
  std::string name;
  std::int64_t duration_ms = 0;
};

struct TurnTiming {
  std::int64_t total_ms = 0;
  std::vector<std::int64_t> round_ms;
  std::vector<ToolCallTiming> tools;
};

inline boost::json::value TurnTimingToJson(const TurnTiming& timing) {
  boost::json::object out{{ "duration_ms", timing.total_ms }};
  if (!timing.round_ms.empty()) {
    boost::json::array rounds;
    for (std::int64_t ms : timing.round_ms) rounds.push_back(ms);
    out["round_ms"] = std::move(rounds);
  }
  if (!timing.tools.empty()) {
    boost::json::array tools;
    for (const ToolCallTiming& tool : timing.tools) {
      tools.push_back(boost::json::object{{ "id", tool.id },
                                          { "name", tool.name },
                                          { "duration_ms", tool.duration_ms }});
    }
    out["tools"] = std::move(tools);
  }
  return out;
}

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
  // The identity the failure had when it was caught, for the boundary that decides what it
  // meant -- not a second copy of the words. Read it by comparison or by truth: no failure
  // enumerator is zero, so a code that carries one is true.
  std::error_code error_code;
  // What the provider sent this turn that no parser read, merged over every round. It rides
  // the turn's usage record, so a product's new field is data rather than a silence.
  boost::json::value unread;
  TurnTiming timing;
  int blocked_tool_calls = 0;
  int unaskable_tool_calls = 0;
  bool only_blocked_calls = false;
  bool only_unaskable_calls = false;
  bool was_command = false;
};

class Executor {
 public:

  Executor();

  void SetSecurityPolicy(const config::SecurityPolicy& policy);
  const config::SecurityPolicy* SecurityPolicy() const {
    return security_policy_.has_value() ? &*security_policy_ : nullptr;
  }

  void Configure(const config::SecurityPolicy& policy, std::string system_prompt) {
    security_policy_ = policy;
    system_prompt_ = std::move(system_prompt);
  }

  void SetStopCheck(std::function<bool()> check) { stop_check_ = std::move(check); }

  // What the catalogue said about the model this turn runs on. Unstated fields do not
  // constrain the turn; a stated field is enforced before a request leaves.
  void SetModelProfile(products::ModelProfile profile) {
    model_profile_ = std::move(profile);
  }
  int EffectiveContextWindow() const {
    return model_profile_.max_input_tokens.value_or(0);
  }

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
    OutputCallback output_callback = nullptr;
    CancelToken cancel_token = nullptr;
    CancelToken command_stop_token = nullptr;
    Continuation* continuation = nullptr;
    std::string endpoint_fingerprint = "";

    static Turn For(LLMProvider& provider, Toolbox& toolbox) {
      Turn turn;
      turn.provider = &provider;
      turn.toolbox = &toolbox;
      return turn;
    }
  };

  ExecutionResult Execute(const std::string& input, Conversation& conversation, Turn turn,
                          std::vector<ContentBlock> attachments = {});

  ExecutionResult Execute(const std::string& input, Conversation& conversation, Turn turn,
                          std::vector<ContentBlock> attachments = {});

  // Coroutine entry point for concurrent turn execution. The caller provides
  // io_context; the coroutine suspends at provider and tool I/O points without
  // blocking the current thread.
  boost::asio::awaitable<ExecutionResult> ExecuteAsync(
      const std::string& input, Conversation& conversation, Turn turn,
      std::vector<ContentBlock> attachments = {},
      boost::asio::io_context& ioc = boost::asio::use_service<boost::asio::io_context>(
          boost::asio::io_context::executor()));

  // Coroutine variant of CallProvider.
  boost::asio::awaitable<ProviderCall> CallProviderAsync(
      Conversation& conversation, const Turn& turn, ExecutionResult& result,
      boost::asio::io_context& ioc);

  // Coroutine variant: runs tool calls, then merges results back on the coroutine thread.
  boost::asio::awaitable<void> RunToolCallsAsync(
      Conversation& conversation, const Turn& turn,
      const std::vector<ToolCall>& calls, ExecutionResult& result,
      boost::asio::io_context& ioc);

  void AddToolSpending(ExecutionResult& result) const;
  void SetDelegate(ToolContext::Delegate delegate) { delegate_ = std::move(delegate); }

 private:
  ExecutionResult RunToolLoop(Conversation& conversation, const Turn& turn);

  ProviderCall CallProvider(Conversation& conversation, const Turn& turn, ExecutionResult& result);

  void RunToolCalls(Conversation& conversation, const Turn& turn,
                    const std::vector<ToolCall>& calls, ExecutionResult& result);

  void AppendAssistantTurn(Conversation& conversation, ChatResult chat_result) const;

  ToolContext BuildToolContext(const Turn& turn);

  bool AskApproval(const std::string& command, std::string& note);

  bool approval_asks_ = false;
  std::function<void(const std::string&)> on_approval_ask;
  std::mutex approval_mtx_;
  std::condition_variable approval_cv_;
  bool approval_answered_ = false;
  bool approval_abandoned_ = false;
  bool approval_allowed_ = false;
  std::string approval_answer_note_;

  std::optional<config::SecurityPolicy> security_policy_;
  products::ModelProfile model_profile_;
  std::string system_prompt_;
  ToolContext::Spending spent_by_tools_;
  int next_tool_call_id_ = 0;
  // Ordered blocks seen so far in the current round, for interrupted turns.
  std::vector<OutputBlock> partial_blocks_;

  std::function<bool()> stop_check_;

  ToolContext::Control control_;
  ToolContext::Delegate delegate_;
  ToolContext::Approval approval_;
};

}  // namespace pu

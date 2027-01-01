// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <chrono>
#include <cstdint>
#include <system_error>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/io_context.hpp>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <boost/json.hpp>

#include "pu/core/cancellation.hpp"
#include "pu/core/tool_types.hpp"
#include "pu/llm/llm_types.hpp"
#include "pu/products/profile.hpp"
#include "pu/core/tool_catalog.hpp"

namespace pu {

class Conversation;
class LLMProvider;

struct Continuation;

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
  int request_tokens = 0;
  int rounds = 0;
  std::string notice;
  std::string model;
  // The assistant node this turn appended to the conversation, empty when the turn
  // produced none. Usage is booked against it, so a turn that never appended one records
  // nothing rather than taking over the row left by the turn before.
  std::string node_id;
  TurnOutcome outcome = TurnOutcome::kCompleted;
  bool has_error = false;
  std::string error_message;
  std::error_code error_code;
  boost::json::value unread;
  TurnTiming timing;
  int blocked_tool_calls = 0;
  int unaskable_tool_calls = 0;
  bool only_blocked_calls = false;
  bool only_unaskable_calls = false;
  bool was_command = false;
  std::optional<std::string> response_id;
  // Whether this turn resumed a server-side response via previous_response_id.
  bool remote_state_resumed = false;
  // Whether the provider refused the remote-state handle and the turn fell back to
  // replaying local history whole. Paid once per session rather than every turn.
  bool remote_state_refused = false;
};

class Executor {
 public:
  Executor();
  ~Executor() = default;

  Executor(const Executor&) = delete;
  Executor& operator=(const Executor&) = delete;

  void SetSecurityPolicy(const SecurityPolicy& policy);
  const SecurityPolicy* GetSecurityPolicy() const {
    return security_policy_.has_value() ? &*security_policy_ : nullptr;
  }

  void Configure(const SecurityPolicy& policy, std::string system_prompt) {
    security_policy_ = policy;
    system_prompt_ = std::move(system_prompt);
  }

  void SetStopCheck(std::function<bool()> check) { stop_check_ = std::move(check); }

  void SetModelProfile(products::ModelProfile profile) {
    model_profile_ = std::move(profile);
  }
  void SetContextWindow(std::optional<int> window) { context_window_ = window; }
  int EffectiveContextWindow() const {
    if (model_profile_.max_input_tokens && *model_profile_.max_input_tokens > 0) {
      return *model_profile_.max_input_tokens;
    }
    if (context_window_ && *context_window_ > 0) return *context_window_;
    return 0;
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
    core::ToolCatalog* tool_catalog = nullptr;
    OutputCallback output_callback = nullptr;
    CancellationToken cancel_token = CancellationToken::None();
    CancellationToken command_stop_token = CancellationToken::None();
    Continuation* continuation = nullptr;
    std::string endpoint_fingerprint = "";

    static Turn For(LLMProvider& provider, core::ToolCatalog& tool_catalog) {
      Turn turn;
      turn.provider = &provider;
      turn.tool_catalog = &tool_catalog;
      return turn;
    }
  };

  // Provider failures and caller stops become ExecutionResult. Other exceptions
  // propagate to the caller; see docs/errors.md.
  boost::asio::awaitable<ExecutionResult> ExecuteAsync(
      const std::string& input, Conversation& conversation, Turn turn,
      std::vector<ContentBlock> attachments,
      boost::asio::io_context& ioc);

  // A blocking adapter over the same coroutine turn loop, for CLI callers.
  // Exceptions propagate unchanged from ExecuteAsync.
  ExecutionResult Execute(const std::string& input, Conversation& conversation, Turn turn,
                          std::vector<ContentBlock> attachments = {});

  // Mechanism: record a turn refusal in an ExecutionResult. Strategy (when and why)
  // stays at the call site.
  static void RefuseTurn(ExecutionResult& result, std::string message);

  // Mechanism: record a turn failure (caught exception) in an ExecutionResult.
  // Strategy (what failed and why) stays at the call site.
  static void FailTurn(ExecutionResult& result, std::error_code code, std::string message);

  void AddToolSpending(ExecutionResult& result) const;
  void SetDelegate(ToolContext::Delegate delegate) { delegate_ = std::move(delegate); }

 private:
  boost::asio::awaitable<ProviderCall> CallProviderAsync(
      Conversation& conversation, const Turn& turn, ExecutionResult& result,
      boost::asio::io_context& ioc);

  boost::asio::awaitable<void> RunToolCallsAsync(
      Conversation& conversation, const Turn& turn,
      const std::vector<ToolCall>& calls, ExecutionResult& result);

  void AppendAssistantTurn(Conversation& conversation, ChatResult chat_result,
                           ExecutionResult& result) const;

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

  std::optional<SecurityPolicy> security_policy_;
  products::ModelProfile model_profile_;
  std::optional<int> context_window_;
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

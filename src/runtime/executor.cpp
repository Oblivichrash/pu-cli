// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/cancellation.hpp"
#include "pu/core/error.hpp"
#include "pu/core/http_error.hpp"
#include "pu/llm/error.hpp"
#include "pu/runtime/executor.hpp"

#include "pu/core/logging.hpp"
#include "pu/core/platform.hpp"
#include "pu/llm/projection.hpp"
#include "pu/session/request.hpp"
#include "pu/tools/toolbox.hpp"

#include <boost/json.hpp>
#include "pu/core/json.hpp"
#include <spdlog/spdlog.h>

#include <chrono>
#include <iostream>
#include <sstream>

namespace pu {

namespace {

constexpr std::chrono::seconds kApprovalTimeout{600};

std::string StopNotice(const std::string& finish_reason) {
  if (finish_reason.empty()) return "";
  if (finish_reason == "length") {
    return "The reply stopped at a token limit, so it may be incomplete. Set "
           "max_tokens for this endpoint to lengthen it, or leave it unset to use the "
           "provider's own limit.";
  }
  if (finish_reason == "content_filter") {
    return "The provider stopped the reply because its content filter matched.";
  }
  spdlog::debug("Provider ended the reply with finish_reason={}", finish_reason);
  return "";
}

std::string WindowNotice(int prompt_tokens, int window) {
  if (window <= 0 || prompt_tokens <= 0) return "";
  const double share = static_cast<double>(prompt_tokens) / static_cast<double>(window);
  if (share < 0.8) return "";
  std::ostringstream oss;
  oss << "This turn's last request was " << prompt_tokens << " of the " << window
      << " tokens this model holds, so the conversation is nearly full. Nothing was shortened: "
         "end the turn, or hand the rest of the work to another agent with ask_dir.";
  return oss.str();
}

std::string TooLargeMessage(const std::string& said, int window) {
  std::ostringstream oss;
  oss << "The conversation outgrew this model's context window";
  if (window > 0) oss << " (" << window << " tokens, from this agent's context_window)";
  oss << ". Nothing was dropped to make it fit: start a new conversation, or hand the rest of "
         "the work to another agent with ask_dir.";
  if (!said.empty()) oss << " The provider said: " << said;
  return oss.str();
}

}  // namespace

Executor::Executor() {
  approval_.ask = [this](const std::string& command, std::string& note) {
    return AskApproval(command, note);
  };
}

void Executor::SetSecurityPolicy(const config::SecurityPolicy& policy) {
  security_policy_ = policy;
}

bool Executor::AskApproval(const std::string& command, std::string& note) {
  {
    std::lock_guard<std::mutex> lock(approval_mtx_);
    approval_answered_ = false;
    approval_answer_note_.clear();
  }
  if (on_approval_ask) on_approval_ask(command);

  std::unique_lock<std::mutex> lock(approval_mtx_);
  const bool released = approval_cv_.wait_for(lock, kApprovalTimeout, [this] {
    return approval_answered_ || approval_abandoned_;
  });
  if (!released) {
    note = "Nobody answered this approval request in time, so the command did not run.";
    spdlog::warn("No answer to the approval of `{}` after {}s", command,
                 kApprovalTimeout.count());
    return false;
  }
  if (approval_abandoned_) {
    approval_abandoned_ = false;
    note = "The page asking for this approval went away, so the command did not run.";
    return false;
  }
  note = approval_answer_note_;
  return approval_allowed_;
}

void Executor::AbandonApproval() {
  {
    std::lock_guard<std::mutex> lock(approval_mtx_);
    approval_abandoned_ = true;
  }
  approval_cv_.notify_all();
}

ExecutionResult Executor::Execute(const std::string& input, Conversation& conversation,
                                  Turn turn, std::vector<ContentBlock> attachments) {
  ExecutionResult invalid;
  if (!turn.provider || !turn.toolbox) {
    invalid.has_error = true;
    invalid.error_message = "Executor::Execute requires a provider and toolbox";
    return invalid;
  }

  if (model_profile_.images.has_value() && !*model_profile_.images) {
    for (const ContentBlock& block : attachments) {
      if (block.kind != BlockKind::kImage) continue;
      invalid.has_error = true;
      invalid.error_code = core::errc::invalid_request;
      invalid.error_message =
          "this model is marked as not accepting pictures in the product's catalogue, so the "
          "picture was not sent. Remove it, or pick a model whose catalogue offers images";
      return invalid;
    }
  }

  ChatMessage user_turn;
  user_turn.role = kUserRole;
  user_turn.SetText(input);
  for (ContentBlock& block : attachments) user_turn.content.push_back(std::move(block));
  conversation.Append(user_turn);

  spent_by_tools_ = ToolContext::Spending{};

  const auto turn_start = std::chrono::steady_clock::now();
  ExecutionResult result = RunToolLoop(conversation, turn);
  AddToolSpending(result);
  result.timing.total_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() -
                                                            turn_start)
          .count();
  return result;
}

void Executor::AddToolSpending(ExecutionResult& result) const {
  const ToolContext::Spending& spent = spent_by_tools_;
  if (spent.prompt_tokens == 0 && spent.completion_tokens == 0 && !spent.cost) return;
  if (!result.usage) result.usage = TokenUsage{};
  result.usage->prompt_tokens += spent.prompt_tokens;
  result.usage->completion_tokens += spent.completion_tokens;
  result.usage->cached_tokens += spent.cached_tokens;
  if (spent.cost) {
    if (!result.usage->cost) {
      result.usage->cost = spent.cost;
    } else if (result.usage->cost->unit == spent.cost->unit) {
      result.usage->cost->amount += spent.cost->amount;
    } else {
      result.usage->cost.reset();
    }
  }
}

ToolContext Executor::BuildToolContext(const Turn& turn) {
  ToolContext tool_ctx;
  if (security_policy_.has_value()) {
    tool_ctx.security = &security_policy_.value();
  } else {
    static const config::SecurityPolicy empty_policy;
    tool_ctx.security = &empty_policy;
    spdlog::warn("No security policy set for Executor. Using empty policy.");
  }

  control_.stop_token = turn.command_stop_token;

  if (turn.command_stop_token) tool_ctx.control = &control_;

  tool_ctx.approval = approval_asks_ ? &approval_ : nullptr;
  tool_ctx.spent = &spent_by_tools_;
  tool_ctx.delegate = delegate_;

  return tool_ctx;
}

void Executor::AppendAssistantTurn(Conversation& conversation, ChatResult chat_result) const {
  ChatMessage assistant_msg;
  assistant_msg.role = kAssistantRole;
  assistant_msg.output_blocks = std::move(chat_result.output_blocks);
  conversation.Append(assistant_msg);
}

// First value wins per path: a field two rounds both carried is recorded once.
[[maybe_unused]] void MergeUnread(boost::json::value& into, const boost::json::value& more) {
  if (!more.is_object()) return;
  if (!into.is_object()) into = boost::json::object{};
  boost::json::object& target = into.as_object();
  for (const auto& member : more.as_object()) {
    if (!target.contains(member.key())) target[member.key()] = member.value();
  }
}

ProviderCall Executor::CallProvider(Conversation& conversation, const Turn& turn,
                                    ExecutionResult& result) {
  session::RequestInputs inputs;
  inputs.system_prompt = system_prompt_;

  std::vector<ChatMessage> history = session::BuildRequestPath(conversation.Graph(), inputs);
  std::vector<ToolDefinition> tools = turn.toolbox->ToolDefinitions();

  ChatRequest request;
  request.history = history;
  request.tools = tools;
  request.cancel_token = turn.cancel_token;
  // Whether the reasoning this turn streamed is mid-line on stderr, for a reader no frame
  // path is forwarding to.
  bool reasoning_open = false;
  const auto close_reasoning = [&] {
    if (reasoning_open) {
      std::cerr << "\n";
      reasoning_open = false;
    }
  };
  if (turn.continuation != nullptr && !turn.continuation->response_id.empty() &&
      turn.continuation->fingerprint == turn.endpoint_fingerprint) {
    request.previous_response_id = turn.continuation->response_id;
  }
  request.on_output = [&](const OutputEvent& event) {
    switch (event.kind) {
      case OutputEvent::Kind::kText: {
        if (event.text.empty()) {
          if (event.starts_block) {
            partial_blocks_.push_back(
                OutputBlock{event.id, OutputBlock::Kind::kText, {}, {}, {}});
            if (turn.output_callback) turn.output_callback(event);
          }
          return;
        }
        result.was_streamed = true;
        result.content.append(event.text);
        if (partial_blocks_.empty() || event.starts_block ||
            partial_blocks_.back().kind != OutputBlock::Kind::kText) {
          partial_blocks_.push_back(
              OutputBlock{event.id, OutputBlock::Kind::kText, event.text, {}, {}, {}});
        } else {
          partial_blocks_.back().text.append(event.text);
        }
        // A turn nobody is watching live still owes its words to the reader: the frame path
        // forwards, and a CLI with no callback writes them as they arrive.
        if (turn.output_callback) {
          turn.output_callback(event);
        } else {
          close_reasoning();
          std::cout << event.text << std::flush;
        }
        break;
      }
      case OutputEvent::Kind::kReasoning: {
        if (event.text.empty()) return;
        if (partial_blocks_.empty() || event.starts_block ||
            partial_blocks_.back().kind != OutputBlock::Kind::kReasoning) {
          partial_blocks_.push_back(OutputBlock{event.id, OutputBlock::Kind::kReasoning,
                                                event.text, event.signature, {}, {}});
        } else {
          partial_blocks_.back().text.append(event.text);
          if (!event.signature.empty()) partial_blocks_.back().signature = event.signature;
        }
        if (turn.output_callback) {
          turn.output_callback(event);
        } else {
          // The reasoning goes beside the answer, on stderr: stdout carries what was asked
          // for, and a pipe reads the reply alone.
          if (!reasoning_open) {
            std::cerr << "\nreasoning:\n";
            reasoning_open = true;
          }
          std::cerr << event.text << std::flush;
        }
        break;
      }
      case OutputEvent::Kind::kToolStart:
      case OutputEvent::Kind::kToolEnd:
        if (turn.output_callback) turn.output_callback(event);
        break;
    }
  };

  try {
    ChatResult chat_result = turn.provider->Chat(request);
    if (turn.continuation != nullptr) {
      turn.continuation->fingerprint = turn.endpoint_fingerprint;
      turn.continuation->response_id = chat_result.response_id.value_or("");
    }
    if (chat_result.usage) {
      if (!result.usage) result.usage = TokenUsage{};
      result.usage->prompt_tokens += chat_result.usage->prompt_tokens;
      result.usage->completion_tokens += chat_result.usage->completion_tokens;
      result.usage->total_tokens += chat_result.usage->total_tokens;
      result.usage->cached_tokens += chat_result.usage->cached_tokens;
      if (chat_result.usage->cost) {
        if (!result.usage->cost) {
          result.usage->cost = chat_result.usage->cost;
        } else if (result.usage->cost->unit == chat_result.usage->cost->unit) {
          result.usage->cost->amount += chat_result.usage->cost->amount;
        } else {
          spdlog::warn("a turn priced in two units; keeping the first ('{}')",
                       result.usage->cost->unit);
        }
      } else if (result.usage->cost) {
        result.usage->cost.reset();
      }
      spdlog::debug("tokens this round: prompt={}, completion={}, total={}, cached={}, cost={}",
                    chat_result.usage->prompt_tokens, chat_result.usage->completion_tokens,
                    chat_result.usage->total_tokens, chat_result.usage->cached_tokens,
                    chat_result.usage->cost ? std::to_string(chat_result.usage->cost->amount) +
                                                  " " + chat_result.usage->cost->unit
                                            : std::string("reported none"));
    }
    close_reasoning();
    MergeUnread(result.unread, chat_result.unread);
    return {.reply = std::move(chat_result), .outcome = ProviderOutcome::kReplied};
  } catch (const std::system_error& e) {
    if (turn.continuation != nullptr) turn.continuation->response_id.clear();
    const bool cancelled = turn.cancel_token && turn.cancel_token.IsCancelled();
    if (cancelled || e.code() == core::errc::cancelled) {
      close_reasoning();
      spdlog::debug("Request stopped by the caller: {}", e.what());
      return {.reply = {}, .outcome = ProviderOutcome::kStopped};
    }
    if (platform::ShutdownRequested()) {
      close_reasoning();
      spdlog::debug("Request abandoned as the process shut down: {}", e.what());
      return {.reply = {}, .outcome = ProviderOutcome::kAbandoned};
    }
    result.has_error = true;
    result.error_code = e.code();
    const bool too_large =
        e.code() == http::errc::payload_too_large || e.code() == llm::errc::request_too_large;
    result.error_message = too_large ? TooLargeMessage(e.what(), EffectiveContextWindow())
                                      : "Request failed: " + std::string(e.what());
    close_reasoning();
    spdlog::error("Provider call failed: {} (code: {} {})", e.what(), e.code().value(), e.code().message());
    return {.reply = {}, .outcome = ProviderOutcome::kFailed};
  }
}

void Executor::RunToolCalls(Conversation& conversation, const Turn& turn,
                            const std::vector<ToolCall>& calls, ExecutionResult& result) {
  ToolContext tool_ctx = BuildToolContext(turn);
  std::vector<ChatMessage> receipts;
  receipts.reserve(calls.size());

  for (const ToolCall& call : calls) {
    if (turn.cancel_token && turn.cancel_token.IsCancelled()) {
      spdlog::debug("Turn cancelled before tool '{}' ran", call.name);
      break;
    }
    if (stop_check_ && stop_check_()) {
      spdlog::debug("Turn stopped before tool '{}' ran", call.name);
      break;
    }

    ++result.tool_call_count;

    if (turn.output_callback) {
      turn.output_callback(ToolStartOutputEvent(call));
    }

    std::string tool_result;
    SetLogToolName(call.name);
    const auto tool_start = std::chrono::steady_clock::now();
    try {
      tool_result = turn.toolbox->ExecuteTool(call.name, call.arguments, tool_ctx);
    } catch (const std::exception& e) {
      tool_result = tools::MakeToolResultJson(false, "",
                                              std::string("Tool execution error: ") + e.what(), -1);
    }
    const std::int64_t tool_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() -
                                                              tool_start)
            .count();
    result.timing.tools.push_back({call.id, call.name, tool_ms});
    SetLogDurationMs(tool_ms);
    spdlog::info("Tool '{}' completed in {} ms", call.name, tool_ms);
    ClearLogToolName();
    ClearLogDurationMs();

    const auto parsed = tools::ParseToolResult(tool_result);
    if (parsed.valid && parsed.blocked) {
      ++result.blocked_tool_calls;
      if (parsed.refusal == tools::Refusal::kNobodyToAsk) ++result.unaskable_tool_calls;
    }

    if (turn.output_callback) {
      const boost::json::value page = parsed.valid ? parsed.page : boost::json::value{};
      turn.output_callback(ToolEndOutputEvent(call.id, call.name, call.arguments,
                                              parsed.valid ? parsed.output : tool_result,
                                              parsed.valid ? parsed.error : std::string{},
                                              page, parsed.agent, tool_ms));
    }

    ChatMessage tool_msg;
    tool_msg.role = "tool";
    tool_msg.SetText(std::move(parsed.valid ? parsed.output : tool_result));
    tool_msg.tool_name = call.name;
    tool_msg.tool_call_id = call.id;
    receipts.push_back(std::move(tool_msg));
  }

  for (ChatMessage& receipt : receipts) conversation.Append(std::move(receipt));

  if (turn.cancel_token && turn.cancel_token.IsCancelled()) {
    conversation.SealInterruptedToolCalls();
  }
}

ExecutionResult Executor::RunToolLoop(Conversation& conversation, const Turn& turn) {
  ExecutionResult result;
  struct RoundTiming {
    std::vector<std::int64_t>& durations_ms;
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();

    ~RoundTiming() {
      durations_ms.push_back(
          std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() -
                                                                started)
              .count());
    }
  };

  // A cancelled stream has no ChatResult, so the ordered blocks the callbacks
  // already saw are the only record of this round. Keep that exact sequence.
  const auto append_partial = [&] {
    if (partial_blocks_.empty()) return;
    ChatMessage partial;
    partial.role = kAssistantRole;
    partial.output_blocks = std::move(partial_blocks_);
    conversation.Append(partial);
    partial_blocks_.clear();
  };

  for (;;) {
    ++result.rounds;
    RoundTiming round_timing(result.timing.round_ms);
    partial_blocks_.clear();

    if (stop_check_ && stop_check_()) {
      spdlog::debug("Turn stopped before round {} asked anything", result.rounds);
      conversation.SealInterruptedToolCalls();
      return result;
    }

    ProviderCall call = CallProvider(conversation, turn, result);
    if (call.outcome == ProviderOutcome::kFailed) break;
    if (call.outcome == ProviderOutcome::kStopped) {
      conversation.SealInterruptedToolCalls();
      append_partial();
      return result;
    }
    if (call.outcome == ProviderOutcome::kAbandoned) {
      append_partial();
      return result;
    }
    ChatResult& chat_result = call.reply;

    std::vector<ToolCall> calls = chat_result.ToolCalls();
    std::string text = chat_result.Content();

    if (calls.empty()) {
      std::string response = text;
      const std::string reasoning_text =
          llm::ProjectReasoningText(ReasoningOutputBlocks(chat_result.output_blocks));
      if (response.empty() && !reasoning_text.empty()) {
        response = reasoning_text;
        spdlog::debug("Using reasoning as final response (reasoning mode)");
      }
      result.content = std::move(response);
      const std::string notice = chat_result.notice;
      const std::string finish_reason = chat_result.finish_reason;
      const std::string model = chat_result.model;
      // The turn's last word belongs to the conversation with everything it carried --
      // reasoning included -- not as bare content appended by the caller.
      AppendAssistantTurn(conversation, std::move(chat_result));
      result.notice = notice;
      if (result.notice.empty()) result.notice = StopNotice(finish_reason);
      if (result.notice.empty() && result.usage) {
        result.notice = WindowNotice(result.usage->prompt_tokens, EffectiveContextWindow());
      }
      if (!model.empty()) {
        result.model = model;
        spdlog::debug("Answered by {}", model);
      }
      break;
    }

    const auto make_tool_id = [this] {
      return "call_" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "_" +
             std::to_string(++next_tool_call_id_);
    };
    for (OutputBlock& block : chat_result.output_blocks) {
      if (block.kind != OutputBlock::Kind::kTool || !block.tool.id.empty()) continue;
      block.tool.id = make_tool_id();
    }
    calls = chat_result.ToolCalls();

    AppendAssistantTurn(conversation, std::move(chat_result));
    RunToolCalls(conversation, turn, calls, result);
  }

  if (result.content.empty() && result.blocked_tool_calls > 0 &&
      result.blocked_tool_calls == result.tool_call_count) {
    result.only_blocked_calls = true;
    result.only_unaskable_calls = result.unaskable_tool_calls == result.blocked_tool_calls;
    if (!result.has_error) {
      result.has_error = true;
      result.error_message =
          result.only_unaskable_calls
              ? "Every tool call this turn made needed approval, and nothing here can ask: "
                "give the agent a command that needs none, or take it off approval_patterns."
              : "Every tool call this turn made was refused by the sandbox; nothing ran.";
    }
    return result;
  }

  if (!result.has_error && result.content.empty() && result.tool_call_count == 0) {
    result.has_error = true;
    result.error_message =
        "Model returned an empty response without any tool calls. "
        "Please check the model binding service or try again.";
    return result;
  }

  if (result.content.empty() && result.tool_call_count > 0) {
    spdlog::info("Tool execution completed without a final text response - considered successful.");
  }

  return result;
}


boost::asio::awaitable<ProviderCall> Executor::CallProviderAsync(
    Conversation& conversation, const Turn& turn, ExecutionResult& result,
    boost::asio::io_context& ioc) {
  session::RequestInputs inputs;
  inputs.system_prompt = system_prompt_;

  std::vector<ChatMessage> history = session::BuildRequestPath(conversation.Graph(), inputs);
  std::vector<ToolDefinition> tools = turn.toolbox->ToolDefinitions();

  ChatRequest request;
  request.history = history;
  request.tools = tools;
  request.cancel_token = turn.cancel_token;

  bool reasoning_open = false;
  const auto close_reasoning = [&] {
    if (reasoning_open) {
      std::cerr << "\n";
      reasoning_open = false;
    }
  };

  const auto on_output = [&](const OutputEvent& event) {
    switch (event.kind) {
      case OutputEvent::Kind::kText: {
        if (partial_blocks_.empty() || event.starts_block ||
            partial_blocks_.back().kind != OutputBlock::Kind::kText) {
          partial_blocks_.push_back(OutputBlock{event.id, OutputBlock::Kind::kText,
                                                event.text, {}, {}, {}});
        } else {
          partial_blocks_.back().text.append(event.text);
        }
        if (turn.output_callback) {
          turn.output_callback(event);
        } else {
          close_reasoning();
          std::cout << event.text << std::flush;
        }
        break;
      }
      case OutputEvent::Kind::kReasoning: {
        if (event.text.empty()) return;
        if (partial_blocks_.empty() || event.starts_block ||
            partial_blocks_.back().kind != OutputBlock::Kind::kReasoning) {
          partial_blocks_.push_back(OutputBlock{event.id, OutputBlock::Kind::kReasoning,
                                                event.text, event.signature, {}, {}});
        } else {
          partial_blocks_.back().text.append(event.text);
          if (!event.signature.empty()) partial_blocks_.back().signature = event.signature;
        }
        if (turn.output_callback) {
          turn.output_callback(event);
        } else {
          if (!reasoning_open) {
            std::cerr << "\nreasoning:\n";
            reasoning_open = true;
          }
          std::cerr << event.text << std::flush;
        }
        break;
      }
      case OutputEvent::Kind::kToolStart:
      case OutputEvent::Kind::kToolEnd:
        if (turn.output_callback) turn.output_callback(event);
        break;
    }
  };

  request.on_output = on_output;

  try {
    ChatResult chat_result = co_await turn.provider->ChatAsync(request, ioc, turn.cancel_token);
    if (turn.continuation != nullptr) {
      turn.continuation->fingerprint = turn.endpoint_fingerprint;
      turn.continuation->response_id = chat_result.response_id.value_or("");
    }
    if (chat_result.usage) {
      if (!result.usage) result.usage = TokenUsage{};
      result.usage->prompt_tokens += chat_result.usage->prompt_tokens;
      result.usage->completion_tokens += chat_result.usage->completion_tokens;
      result.usage->total_tokens += chat_result.usage->total_tokens;
      result.usage->cached_tokens += chat_result.usage->cached_tokens;
      if (chat_result.usage->cost) {
        if (!result.usage->cost) {
          result.usage->cost = chat_result.usage->cost;
        } else if (result.usage->cost->unit == chat_result.usage->cost->unit) {
          result.usage->cost->amount += chat_result.usage->cost->amount;
        } else {
          spdlog::warn("a turn priced in two units; keeping the first ('{}')",
                       result.usage->cost->unit);
        }
      } else if (result.usage->cost) {
        result.usage->cost.reset();
      }
      spdlog::debug("tokens this round: prompt={}, completion={}, total={}, cached={}, cost={}",
                    chat_result.usage->prompt_tokens, chat_result.usage->completion_tokens,
                    chat_result.usage->total_tokens, chat_result.usage->cached_tokens,
                    chat_result.usage->cost ? std::to_string(chat_result.usage->cost->amount) +
                                                  " " + chat_result.usage->cost->unit
                                            : std::string("reported none"));
    }
    close_reasoning();
    MergeUnread(result.unread, chat_result.unread);
    co_return ProviderCall{.reply = std::move(chat_result), .outcome = ProviderOutcome::kReplied};
  } catch (const std::system_error& e) {
    if (turn.continuation != nullptr) turn.continuation->response_id.clear();
    const bool cancelled = turn.cancel_token && turn.cancel_token.IsCancelled();
    if (cancelled || e.code() == core::errc::cancelled) {
      close_reasoning();
      spdlog::debug("Request stopped by the caller: {}", e.what());
      co_return ProviderCall{.reply = {}, .outcome = ProviderOutcome::kStopped};
    }
    if (platform::ShutdownRequested()) {
      close_reasoning();
      spdlog::debug("Request abandoned as the process shut down: {}", e.what());
      co_return ProviderCall{.reply = {}, .outcome = ProviderOutcome::kAbandoned};
    }
    result.has_error = true;
    result.error_code = e.code();
    const bool too_large =
        e.code() == http::errc::payload_too_large || e.code() == llm::errc::request_too_large;
    result.error_message = too_large ? TooLargeMessage(e.what(), EffectiveContextWindow())
                                      : "Request failed: " + std::string(e.what());
    close_reasoning();
    spdlog::error("Provider call failed: {} (code: {} {})", e.what(), e.code().value(), e.code().message());
    co_return ProviderCall{.reply = {}, .outcome = ProviderOutcome::kFailed};
  }
}

boost::asio::awaitable<void> Executor::RunToolCallsAsync(
    Conversation& conversation,
    const Turn& turn,
    const std::vector<ToolCall>& calls, ExecutionResult& result,
    boost::asio::io_context& /*ioc*/) {
  ToolContext tool_ctx = BuildToolContext(turn);
  std::vector<ChatMessage> receipts;
  receipts.reserve(calls.size());

  for (const ToolCall& call : calls) {
    if (turn.cancel_token && turn.cancel_token.IsCancelled()) {
      spdlog::debug("Turn cancelled before tool '{}' ran", call.name);
      break;
    }
    if (stop_check_ && stop_check_()) {
      spdlog::debug("Turn stopped before tool '{}' ran", call.name);
      break;
    }

    ++result.tool_call_count;

    if (turn.output_callback) {
      turn.output_callback(ToolStartOutputEvent(call));
    }

    std::string tool_result;
    SetLogToolName(call.name);
    const auto tool_start = std::chrono::steady_clock::now();
    try {
      tool_result = turn.toolbox->ExecuteTool(call.name, call.arguments, tool_ctx);
    } catch (const std::exception& e) {
      tool_result = tools::MakeToolResultJson(false, "",
                                              std::string("Tool execution error: ") + e.what(), -1);
    }
    const std::int64_t tool_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() -
                                                              tool_start)
            .count();
    result.timing.tools.push_back({call.id, call.name, tool_ms});
    SetLogDurationMs(tool_ms);
    spdlog::info("Tool '{}' completed in {} ms", call.name, tool_ms);

    const auto parsed = tools::ParseToolResult(tool_result);
    if (parsed.valid && parsed.blocked) {
      ++result.blocked_tool_calls;
      if (parsed.refusal == tools::Refusal::kNobodyToAsk) ++result.unaskable_tool_calls;
    }

    const std::string tool_output = parsed.valid ? parsed.output : tool_result;
    const boost::json::value page = parsed.valid ? parsed.page : boost::json::value{};

    ChatMessage receipt_msg;
    receipt_msg.role = kToolRole;
    receipt_msg.SetText(tool_output);
    receipt_msg.tool_name = call.name;
    receipt_msg.tool_call_id = call.id;
    receipts.push_back(std::move(receipt_msg));

    if (turn.output_callback) {
      turn.output_callback(ToolEndOutputEvent(call.id, call.name, call.arguments,
                                              tool_output,
                                              parsed.valid ? parsed.error : std::string{},
                                              page, parsed.agent, tool_ms));
    }
  }

  for (ChatMessage& receipt : receipts) conversation.Append(std::move(receipt));

  co_return;
}

boost::asio::awaitable<ExecutionResult> Executor::ExecuteAsync(
    const std::string& input, Conversation& conversation, Turn turn,
    std::vector<ContentBlock> attachments, boost::asio::io_context& ioc) {
  if (!turn.provider || !turn.toolbox) {
    ExecutionResult invalid{};
    invalid.has_error = true;
    invalid.error_code = core::errc::invalid_request;
    invalid.error_message = "Executor::ExecuteAsync requires a provider and toolbox";
    co_return invalid;
  }

  ExecutionResult invalid{};
  invalid.has_error = true;
  invalid.error_code = core::errc::invalid_request;
  invalid.error_message = "Executor::ExecuteAsync requires a provider and toolbox";

  if (model_profile_.images.has_value() && !*model_profile_.images) {
    for (const ContentBlock& block : attachments) {
      if (block.kind != BlockKind::kImage) continue;
      invalid.has_error = true;
      invalid.error_code = core::errc::invalid_request;
      invalid.error_message =
          "this model is marked as not accepting pictures in the product's catalogue, so the "
          "picture was not sent. Remove it, or pick a model whose catalogue offers images";
      co_return invalid;
    }
  }

  ChatMessage user_turn;
  user_turn.role = kUserRole;
  user_turn.SetText(input);
  for (ContentBlock& block : attachments) user_turn.content.push_back(std::move(block));
  conversation.Append(user_turn);

  spent_by_tools_ = ToolContext::Spending{};

  const auto turn_start = std::chrono::steady_clock::now();
  ExecutionResult result;

  while (true) {
    ProviderCall call = co_await CallProviderAsync(conversation, turn, result, ioc);

    if (call.outcome == ProviderOutcome::kStopped ||
        call.outcome == ProviderOutcome::kAbandoned ||
        call.outcome == ProviderOutcome::kFailed) {
      result.has_error = call.outcome == ProviderOutcome::kFailed;
      break;
    }

    ChatResult& chat_result = call.reply;

    std::vector<ToolCall> calls = chat_result.ToolCalls();
    std::string text = chat_result.Content();

    if (calls.empty()) {
      std::string response = text;
      const std::string reasoning_text =
          llm::ProjectReasoningText(ReasoningOutputBlocks(chat_result.output_blocks));
      if (response.empty() && !reasoning_text.empty()) {
        response = reasoning_text;
        spdlog::debug("Using reasoning as final response (reasoning mode)");
      }
      result.content = std::move(response);
      const std::string notice = chat_result.notice;
      const std::string finish_reason = chat_result.finish_reason;
      const std::string model = chat_result.model;
      AppendAssistantTurn(conversation, std::move(chat_result));
      result.notice = notice;
      if (result.notice.empty()) result.notice = StopNotice(finish_reason);
      if (result.notice.empty() && result.usage) {
        result.notice = WindowNotice(result.usage->prompt_tokens, EffectiveContextWindow());
      }
      if (!model.empty()) {
        result.model = model;
        spdlog::debug("Answered by {}", model);
      }
      break;
    }

    const auto make_tool_id = [this] {
      return "call_" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "_" +
             std::to_string(++next_tool_call_id_);
    };
    for (OutputBlock& block : chat_result.output_blocks) {
      if (block.kind != OutputBlock::Kind::kTool || !block.tool.id.empty()) continue;
      block.tool.id = make_tool_id();
    }
    calls = chat_result.ToolCalls();

    AppendAssistantTurn(conversation, std::move(chat_result));
    co_await RunToolCallsAsync(conversation, turn, calls, result, ioc);
  }

  if (result.content.empty() && result.blocked_tool_calls > 0 &&
      result.blocked_tool_calls == result.tool_call_count) {
    result.only_blocked_calls = true;
    result.only_unaskable_calls = result.unaskable_tool_calls == result.blocked_tool_calls;
    if (!result.has_error) {
      result.has_error = true;
      result.error_message =
          result.only_unaskable_calls
              ? "Every tool call this turn made needed approval, and nothing here can ask: "
                "give the agent a command that needs none, or take it off approval_patterns."
              : "Every tool call this turn made was refused by the sandbox; nothing ran.";
    }
    co_return result;
  }

  if (!result.has_error && result.content.empty() && result.tool_call_count == 0) {
    result.has_error = true;
    result.error_message =
        "Model returned an empty response without any tool calls. "
        "Please check the model binding service or try again.";
    co_return result;
  }

  if (result.content.empty() && result.tool_call_count > 0) {
    spdlog::info("Tool execution completed without a final text response - considered successful.");
  }

  result.timing.total_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() -
                                                            turn_start)
          .count();
  AddToolSpending(result);
  co_return result;
}
}  // namespace pu

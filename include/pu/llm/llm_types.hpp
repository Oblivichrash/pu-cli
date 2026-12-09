// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include "pu/core/cancel.hpp"
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <boost/json.hpp>


#include "pu/core/json.hpp"
#include "pu/core/tool_types.hpp"
#include "pu/llm/content.hpp"

namespace pu {


// The level as the file wrote it: "auto" is the absence of one, anything else is
// the vendor's word kept verbatim, known to this build or not.
inline std::string ReadThinkingWord(const boost::json::value& j) {
  if (json::HasKey(j, "thinking") && j.at("thinking").is_string()) {
    return boost::json::value_to<std::string>(j.at("thinking"));
  }
  return "auto";
}

inline constexpr const char* kUserRole = "user";
inline constexpr const char* kAssistantRole = "assistant";
inline constexpr const char* kSystemRole = "system";
inline constexpr const char* kToolRole = "tool";

struct ReasoningBlock {
  std::string text;
  std::string signature;
  boost::json::value raw;
};

struct ChatMessage {
  int id = 0;
  std::string timestamp = "";
  std::string role;
  std::vector<ContentBlock> content = {};
  std::string tool_name = "";
  boost::json::value tool_calls = nullptr;
  std::vector<ReasoningBlock> reasoning = {};
  std::string tool_call_id = "";

  std::string Text() const { return JoinedText(content); }
  void SetText(std::string text) { content = TextContent(std::move(text)); }

  bool HasToolCalls() const {
    const boost::json::array* calls = tool_calls.if_array();
    return calls != nullptr && !calls->empty();
  }
};

struct Cost {
  double amount = 0.0;
  std::string unit;
};

struct TokenUsage {
  int prompt_tokens = 0;
  int completion_tokens = 0;
  int total_tokens = 0;
  int cached_tokens = 0;
  std::optional<Cost> cost;
};

using TokenCallback = std::function<void(std::string_view)>;

// A reasoning delta as the provider emitted it. `starts_block` is true only when
// the provider opens a new reasoning block, so a caller can mirror the model's
// own block boundaries without guessing from text or tool calls.
struct ReasoningDelta {
  std::string_view text;
  bool starts_block = false;
};
using ReasoningCallback = std::function<void(ReasoningDelta)>;

struct ChatResult {
  std::string content;
  std::vector<ReasoningBlock> reasoning;
  std::vector<ToolCall> tool_calls;
  std::optional<TokenUsage> usage;
  boost::json::value raw_usage;
  std::vector<std::string> unread_fields;
  std::string finish_reason;
  std::string model;
  std::optional<std::string> response_id;
  // What the provider had to change to get an answer, said once for the turn.
  std::string notice;
};

struct ChatRequest {
  std::span<const ChatMessage> history;
  std::span<const ToolDefinition> tools;
  TokenCallback on_content;
  ReasoningCallback on_reasoning;
  std::function<void(const ToolCall&)> on_tool_call;
  CancelToken cancel_token;
  std::optional<std::string> previous_response_id;

  ChatRequest() = default;

  ChatRequest(std::span<const ChatMessage> history_messages,
              std::span<const ToolDefinition> tool_definitions)
      : history(history_messages), tools(tool_definitions) {}

  ChatRequest(std::span<const ChatMessage> history_messages,
              std::span<const ToolDefinition> tool_definitions, TokenCallback content)
      : history(history_messages), tools(tool_definitions), on_content(std::move(content)) {}
};

}  // namespace pu

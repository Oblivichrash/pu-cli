// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <boost/json.hpp>

#include "pu/core/base.hpp"
#include "pu/core/json.hpp"
#include "pu/core/tool_types.hpp"
#include "pu/llm/content.hpp"

namespace pu {

enum class ThinkingLevel {
  kServerDefault,
  kNone,
  kMinimal,
  kLow,
  kMedium,
  kHigh,
  kXhigh,
  kMax,
  kUltra,
};

inline const char* ThinkingLevelName(ThinkingLevel level) {
  switch (level) {
    case ThinkingLevel::kNone:
      return "none";
    case ThinkingLevel::kMinimal:
      return "minimal";
    case ThinkingLevel::kLow:
      return "low";
    case ThinkingLevel::kMedium:
      return "medium";
    case ThinkingLevel::kHigh:
      return "high";
    case ThinkingLevel::kXhigh:
      return "xhigh";
    case ThinkingLevel::kMax:
      return "max";
    case ThinkingLevel::kUltra:
      return "ultra";
    case ThinkingLevel::kServerDefault:
      break;
  }
  return "default";
}

inline ThinkingLevel ParseThinkingLevel(const std::string& name) {
  if (name == "none") return ThinkingLevel::kNone;
  if (name == "minimal") return ThinkingLevel::kMinimal;
  if (name == "low") return ThinkingLevel::kLow;
  if (name == "medium") return ThinkingLevel::kMedium;
  if (name == "high") return ThinkingLevel::kHigh;
  if (name == "xhigh") return ThinkingLevel::kXhigh;
  if (name == "max") return ThinkingLevel::kMax;
  if (name == "ultra") return ThinkingLevel::kUltra;
  return ThinkingLevel::kServerDefault;
}

// The name a reasoning-capable vendor's own field reads: an OpenAI-compatible
// `reasoning_effort`. The levels this build names do not all have a spelling the
// vendor knows, so two of them answer a level the vendor does understand rather
// than a word it would refuse.
inline const char* ThinkingEffortName(ThinkingLevel level) {
  switch (level) {
    case ThinkingLevel::kMinimal:
      return "low";
    case ThinkingLevel::kMedium:
      return "high";
    case ThinkingLevel::kXhigh:
      return "high";
    case ThinkingLevel::kUltra:
      return "max";
    default:
      break;
  }
  return ThinkingLevelName(level);
}

inline ThinkingLevel ReadThinkingLevel(const boost::json::value& j) {
  if (json::HasKey(j, "thinking") && j.at("thinking").is_string()) {
    return ParseThinkingLevel(boost::json::value_to<std::string>(j.at("thinking")));
  }
  return ThinkingLevel::kServerDefault;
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
};

struct ChatRequest {
  std::span<const ChatMessage> history;
  std::span<const ToolDefinition> tools;
  TokenCallback on_content;
  TokenCallback on_reasoning;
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

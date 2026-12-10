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
#include "pu/llm/output_block.hpp"

namespace pu {

inline constexpr const char* kUserRole = "user";
inline constexpr const char* kAssistantRole = "assistant";
inline constexpr const char* kSystemRole = "system";
inline constexpr const char* kToolRole = "tool";

struct ReasoningBlock {
  std::string text;
  std::string signature;
};

struct ChatMessage {
  int id = 0;
  std::string timestamp = "";
  std::string role;
  std::vector<ContentBlock> content = {};
  std::string tool_name = "";
  std::string tool_call_id = "";
  std::vector<OutputBlock> output_blocks = {};

  std::string Text() const {
    if (!output_blocks.empty()) {
      std::string text;
      for (const OutputBlock& block : output_blocks) {
        if (block.kind == OutputBlock::Kind::kText) text += block.text;
      }
      return text;
    }
    return JoinedText(content);
  }
  void SetText(std::string text) { content = TextContent(std::move(text)); }

  // Provider request views derived from the stored stream. These are helpers,
  // not extra state: the ordered blocks are the single source of truth.
  std::vector<ReasoningBlock> ReasoningBlocks() const {
    std::vector<ReasoningBlock> out;
    for (const OutputBlock& block : output_blocks) {
      if (block.kind == OutputBlock::Kind::kReasoning) {
        out.push_back({block.text, block.signature});
      }
    }
    return out;
  }

  boost::json::array ToolCallsJson() const {
    boost::json::array out;
    for (const OutputBlock& block : output_blocks) {
      if (block.kind != OutputBlock::Kind::kTool) continue;
      boost::json::object fn;
      fn["name"] = block.tool.name;
      fn["arguments"] = block.tool.arguments;
      boost::json::object call;
      call["id"] = block.tool.id;
      call["type"] = "function";
      call["function"] = std::move(fn);
      out.push_back(std::move(call));
    }
    return out;
  }

  bool HasToolCalls() const {
    for (const OutputBlock& block : output_blocks) {
      if (block.kind == OutputBlock::Kind::kTool) return true;
    }
    return false;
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
  std::vector<OutputBlock> output_blocks;
  std::optional<TokenUsage> usage;
  std::string finish_reason;
  std::string model;
  std::optional<std::string> response_id;
  // Derived views kept for callers that still read the old shape. Providers
  // write only `output_blocks`; these are refreshed by the streaming layer.
  std::string content;
  std::vector<ReasoningBlock> reasoning;
  std::vector<ToolCall> tool_calls;

  // What the provider had to change to get an answer, said once for the turn.
  std::string notice;

  // Derived views only; the ordered blocks are the single source of truth.
  std::string Content() const {
    if (output_blocks.empty()) return content;
    std::string out;
    for (const OutputBlock& block : output_blocks) {
      if (block.kind == OutputBlock::Kind::kText) out += block.text;
    }
    return out;
  }

  std::vector<ReasoningBlock> ReasoningBlocks() const {
    if (output_blocks.empty()) return reasoning;
    std::vector<ReasoningBlock> out;
    for (const OutputBlock& block : output_blocks) {
      if (block.kind == OutputBlock::Kind::kReasoning) {
        out.push_back({block.text, block.signature});
      }
    }
    return out;
  }

  std::vector<ToolCall> ToolCalls() const {
    if (output_blocks.empty()) return tool_calls;
    std::vector<ToolCall> out;
    for (const OutputBlock& block : output_blocks) {
      if (block.kind == OutputBlock::Kind::kTool) out.push_back(block.tool);
    }
    return out;
  }
};

struct ChatRequest {
  std::span<const ChatMessage> history;
  std::span<const ToolDefinition> tools;
  TokenCallback on_content;
  ReasoningCallback on_reasoning;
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

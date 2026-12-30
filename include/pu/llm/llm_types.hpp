// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include "pu/core/cancellation.hpp"
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>



#include "pu/core/json.hpp"
#include "pu/core/tool_types.hpp"
#include "pu/core/uuid.hpp"

namespace pu::llm {

struct RequestStyle {
  std::vector<std::string> static_headers;
  std::vector<std::string> (*turn_headers)(std::string_view conversation_id) = nullptr;
  std::string conversation_id;

  std::vector<std::string> Headers() const {
    std::vector<std::string> headers = static_headers;
    if (turn_headers != nullptr) {
      const std::vector<std::string> turn = turn_headers(conversation_id);
      headers.insert(headers.end(), turn.begin(), turn.end());
    }
    return headers;
  }
};

}  // namespace pu::llm

namespace pu {

enum class BlockKind {
  kText,
  kImage,
  kFile,
};

inline constexpr const char* kTextBlockName = "text";
inline constexpr const char* kImageBlockName = "image";
inline constexpr const char* kFileBlockName = "file";

const char* BlockKindName(BlockKind kind);
BlockKind BlockKindFromName(std::string_view name);

struct ContentBlock {
  BlockKind kind = BlockKind::kText;
  std::string text;        // kText: the words
  std::string data;
  std::string media_type;  // kImage/kFile: "image/png", "text/plain"
  std::string name;        // kFile: the file's own name, for a reader that shows one
  std::string source;      // the pager buffer holding the bytes; empty for inline text

  bool IsText() const { return kind == BlockKind::kText; }
  bool HasPayload() const { return !data.empty(); }
};

inline std::vector<ContentBlock> TextContent(std::string text) {
  return {ContentBlock{BlockKind::kText, std::move(text), {}, {}, {}, {}}};
}

std::string JoinedText(const std::vector<ContentBlock>& blocks);

bool HasAttachment(const std::vector<ContentBlock>& blocks);

enum class OutputToolStatus {
  kPending,
  kCompleted,
  kInterrupted,
};

inline constexpr const char* kOutputToolStatusPending = "pending";
inline constexpr const char* kOutputToolStatusCompleted = "completed";
inline constexpr const char* kOutputToolStatusInterrupted = "interrupted";

inline const char* OutputToolStatusName(OutputToolStatus status) {
  switch (status) {
    case OutputToolStatus::kCompleted:
      return kOutputToolStatusCompleted;
    case OutputToolStatus::kInterrupted:
      return kOutputToolStatusInterrupted;
    case OutputToolStatus::kPending:
      return kOutputToolStatusPending;
  }
  return kOutputToolStatusPending;
}

inline OutputToolStatus OutputToolStatusFromName(std::string_view name) {
  if (name == kOutputToolStatusCompleted) return OutputToolStatus::kCompleted;
  if (name == kOutputToolStatusInterrupted) return OutputToolStatus::kInterrupted;
  return OutputToolStatus::kPending;
}

// One item in the model's output stream, in the order it was emitted. Text,
// reasoning and tool calls are peers here: a tool call is not a child of the
// reasoning that preceded it. This is the stored and replayed form of a model
// reply; provider request views are derived from it when a route needs them.
struct OutputBlock {
  enum class Kind { kText, kReasoning, kTool };

  std::string id;
  Kind kind = Kind::kText;
  std::string text;
  // The server-side response this block belongs to, when the route carries remote state.
  // Empty for protocols that do not resume a server response.
  std::optional<std::string> response_id;
  // Anthropic returns a signature with a reasoning block and requires it back
  // verbatim on later turns. It belongs to this block, not to a parallel list.
  std::string signature;
  ToolCall tool;
  OutputToolStatus tool_status = OutputToolStatus::kPending;

  OutputBlock() = default;

  OutputBlock(Kind block_kind, std::string block_text, std::string block_signature,
              ToolCall block_tool,
              OutputToolStatus block_status = OutputToolStatus::kPending)
      : id(block_kind == Kind::kTool && !block_tool.id.empty() ? block_tool.id : uuid::Generate()),
        kind(block_kind),
        text(std::move(block_text)),
        signature(std::move(block_signature)),
        tool(std::move(block_tool)),
        tool_status(block_status) {}

  OutputBlock(std::string block_id, Kind block_kind, std::string block_text,
              std::string block_signature, ToolCall block_tool,
              OutputToolStatus block_status = OutputToolStatus::kPending)
      : id(std::move(block_id)),
        kind(block_kind),
        text(std::move(block_text)),
        signature(std::move(block_signature)),
        tool(std::move(block_tool)),
        tool_status(block_status) {}
};

inline constexpr const char* kOutputTextBlockName = "text";
inline constexpr const char* kOutputReasoningBlockName = "reasoning";
inline constexpr const char* kOutputToolBlockName = "tool";

inline const char* OutputBlockKindName(OutputBlock::Kind kind) {
  switch (kind) {
    case OutputBlock::Kind::kReasoning:
      return kOutputReasoningBlockName;
    case OutputBlock::Kind::kTool:
      return kOutputToolBlockName;
    case OutputBlock::Kind::kText:
      return kOutputTextBlockName;
  }
  return kOutputTextBlockName;
}

inline OutputBlock::Kind OutputBlockKindFromName(std::string_view name) {
  if (name == kOutputReasoningBlockName) return OutputBlock::Kind::kReasoning;
  if (name == kOutputToolBlockName) return OutputBlock::Kind::kTool;
  return OutputBlock::Kind::kText;
}

template <typename Blocks>
std::vector<const OutputBlock*> ReasoningOutputBlocks(const Blocks& blocks) {
  std::vector<const OutputBlock*> out;
  for (const OutputBlock& block : blocks) {
    if (block.kind == OutputBlock::Kind::kReasoning) out.push_back(&block);
  }
  return out;
}

inline boost::json::value ToolCallToOutputJson(const ToolCall& call) {
  return boost::json::value{
      {"id", call.id},
      {"name", call.name},
      {"arguments", call.arguments},
  };
}

inline ToolCall ToolCallFromOutputJson(const boost::json::value& value) {
  ToolCall call;
  call.id = json::ValueOrDefault<std::string>(value, "id", "");
  call.name = json::ValueOrDefault<std::string>(value, "name", "");
  call.arguments = json::ValueOrDefault<boost::json::value>(value, "arguments", boost::json::object{});
  return call;
}

inline boost::json::value OutputBlockToJson(const OutputBlock& block) {
  boost::json::object out{{"kind", OutputBlockKindName(block.kind)}};
  if (!block.id.empty()) out["id"] = block.id;
  if (block.response_id) out["response_id"] = *block.response_id;
  if (block.kind == OutputBlock::Kind::kTool) {
    out["tool"] = ToolCallToOutputJson(block.tool);
    out["status"] = OutputToolStatusName(block.tool_status);
  } else {
    out["text"] = block.text;
    if (block.kind == OutputBlock::Kind::kReasoning && !block.signature.empty()) {
      out["signature"] = block.signature;
    }
  }
  return out;
}

inline std::string ConcatText(const std::vector<OutputBlock>& blocks) {
  std::string out;
  for (const OutputBlock& block : blocks) {
    if (block.kind == OutputBlock::Kind::kText) out += block.text;
  }
  return out;
}

inline bool HasToolCalls(const std::vector<OutputBlock>& blocks) {
  for (const OutputBlock& block : blocks) {
    if (block.kind == OutputBlock::Kind::kTool) return true;
  }
  return false;
}

inline std::vector<ToolCall> ToolCallsOf(const std::vector<OutputBlock>& blocks) {
  std::vector<ToolCall> out;
  for (const OutputBlock& block : blocks) {
    if (block.kind == OutputBlock::Kind::kTool) out.push_back(block.tool);
  }
  return out;
}

inline boost::json::array ProjectToolCallsJson(const std::vector<OutputBlock>& blocks) {
  boost::json::array out;
  for (const OutputBlock& block : blocks) {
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

inline OutputBlock OutputBlockFromJson(const boost::json::value& value) {
  OutputBlock block;
  block.id = json::ValueOrDefault<std::string>(value, "id", "");
  block.kind = OutputBlockKindFromName(
      json::ValueOrDefault<std::string>(value, "kind", kOutputTextBlockName));
  block.response_id = json::ValueOrDefault<std::optional<std::string>>(
      value, "response_id", std::optional<std::string>{});
  block.text = json::ValueOrDefault<std::string>(value, "text", "");
  block.signature = json::ValueOrDefault<std::string>(value, "signature", "");
  if (block.kind == OutputBlock::Kind::kTool && json::HasKey(value, "tool")) {
    block.tool = ToolCallFromOutputJson(value.at("tool"));
    block.tool_status = OutputToolStatusFromName(
        json::ValueOrDefault<std::string>(value, "status", kOutputToolStatusPending));
  }
  return block;
}

inline constexpr const char* kUserRole = "user";
inline constexpr const char* kAssistantRole = "assistant";
inline constexpr const char* kSystemRole = "system";
inline constexpr const char* kToolRole = "tool";

struct ChatMessage {
  int id = 0;
  std::string timestamp = "";
  std::string role;
  std::vector<ContentBlock> content = {};
  std::string tool_name = "";
  std::string tool_call_id = "";
  std::vector<OutputBlock> output_blocks = {};

  std::string Text() const {
    if (role == kAssistantRole) return ConcatText(output_blocks);
    return JoinedText(content);
  }
  void SetText(std::string text) { content = TextContent(std::move(text)); }

};

struct TokenUsage {
  int prompt_tokens = 0;
  int completion_tokens = 0;
  int total_tokens = 0;
  int cached_tokens = 0;
  // The reasoning a product counts separately from the reply, where it reports one.
  std::optional<int> reasoning_tokens;
  std::optional<Cost> cost;
};

// One live event in the canonical output stream. Text and reasoning deltas carry
// the provider's own block boundaries; tool events carry the boundary between a
// model call and the result of running it. This is the only live surface above
// the provider layer.
struct OutputEvent {
  enum class Kind { kText, kReasoning, kToolStart, kToolEnd };

  std::string id;
  Kind kind = Kind::kText;
  std::string text;
  bool starts_block = false;
  std::string signature;
  // The server-side response this event belongs to, when the route carries remote state.
  std::optional<std::string> response_id;

  ToolCall tool;
  std::string tool_id;
  std::string tool_name;
  boost::json::value arguments;
  std::string output;
  std::string error;
  boost::json::value page;
  boost::json::value agent;
  std::int64_t duration_ms = 0;
};

inline OutputEvent TextOutputEvent(std::string text, bool starts_block, std::string id = {}) {
  OutputEvent event;
  event.id = id.empty() ? uuid::Generate() : std::move(id);
  event.kind = OutputEvent::Kind::kText;
  event.text = std::move(text);
  event.starts_block = starts_block;
  return event;
}

inline OutputEvent ReasoningOutputEvent(std::string text, bool starts_block,
                                        std::string signature = {}, std::string id = {}) {
  OutputEvent event;
  event.id = id.empty() ? uuid::Generate() : std::move(id);
  event.kind = OutputEvent::Kind::kReasoning;
  event.text = std::move(text);
  event.starts_block = starts_block;
  event.signature = std::move(signature);
  return event;
}

inline OutputEvent ToolStartOutputEvent(ToolCall call) {
  OutputEvent event;
  event.id = call.id.empty() ? uuid::Generate() : call.id;
  event.kind = OutputEvent::Kind::kToolStart;
  event.tool = std::move(call);
  return event;
}

inline OutputEvent ToolEndOutputEvent(std::string id, std::string name,
                                      boost::json::value arguments, std::string output,
                                      std::string error, boost::json::value page,
                                      boost::json::value agent, std::int64_t duration_ms) {
  OutputEvent event;
  event.id = event.tool_id = id;
  event.kind = OutputEvent::Kind::kToolEnd;
  event.tool_name = std::move(name);
  event.arguments = std::move(arguments);
  event.output = std::move(output);
  event.error = std::move(error);
  event.page = std::move(page);
  event.agent = std::move(agent);
  event.duration_ms = duration_ms;
  return event;
}

using OutputCallback = std::function<void(const OutputEvent&)>;

struct ChatResult {
  std::vector<OutputBlock> output_blocks;
  std::optional<TokenUsage> usage;
  std::string finish_reason;
  std::string model;
  std::optional<std::string> response_id;
  // Set when a provider refused a previous_response_id handle and replayed the
  // local history whole. The reply earned that way carries no continuation handle.
  bool remote_state_refused = false;

  // What the provider sent this turn that no parser read, by dotted path with the value it
  // carried (capped). The turn's record keeps it, so a product's new field is data rather
  // than a silence.
  boost::json::value unread;

  // What the provider had to change to get an answer, said once for the turn.
  std::string notice;

  // Derived views only; the ordered blocks are the single source of truth.
  std::string Content() const { return ConcatText(output_blocks); }
  std::vector<ToolCall> ToolCalls() const { return ToolCallsOf(output_blocks); }
};

struct ChatRequest {
  std::span<const ChatMessage> history;
  std::span<const ToolDefinition> tools;
  OutputCallback on_output;
  CancellationToken cancel_token;
  std::optional<std::string> previous_response_id;

  ChatRequest() = default;

  ChatRequest(std::span<const ChatMessage> history_messages,
              std::span<const ToolDefinition> tool_definitions)
      : history(history_messages), tools(tool_definitions) {}

  ChatRequest(std::span<const ChatMessage> history_messages,
              std::span<const ToolDefinition> tool_definitions, OutputCallback output)
      : history(history_messages), tools(tool_definitions), on_output(std::move(output)) {}
};

}  // namespace pu

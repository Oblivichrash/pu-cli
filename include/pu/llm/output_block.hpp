// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/json.hpp>

#include "pu/core/json.hpp"
#include "pu/core/tool_types.hpp"

namespace pu {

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
  Kind kind = Kind::kText;
  std::string text;
  // Anthropic returns a signature with a thinking block and requires it back
  // verbatim on later turns. It belongs to this block, not to a parallel list.
  std::string signature;
  ToolCall tool;
  OutputToolStatus tool_status = OutputToolStatus::kPending;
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

inline OutputBlock OutputBlockFromJson(const boost::json::value& value) {
  OutputBlock block;
  block.kind = OutputBlockKindFromName(
      json::ValueOrDefault<std::string>(value, "kind", kOutputTextBlockName));
  block.text = json::ValueOrDefault<std::string>(value, "text", "");
  block.signature = json::ValueOrDefault<std::string>(value, "signature", "");
  if (block.kind == OutputBlock::Kind::kTool && json::HasKey(value, "tool")) {
    block.tool = ToolCallFromOutputJson(value.at("tool"));
    block.tool_status = OutputToolStatusFromName(
        json::ValueOrDefault<std::string>(value, "status", kOutputToolStatusPending));
  }
  return block;
}

}  // namespace pu

// SPDX-License-Identifier: GPL-3.0-only
#include "output_frames.hpp"

namespace pu::serve::detail {

namespace {

const char* uiKind(const OutputBlock& block) {
  switch (block.kind) {
    case OutputBlock::Kind::kReasoning:
      return "reasoning";
    case OutputBlock::Kind::kTool:
      return "tool";
    case OutputBlock::Kind::kText:
      return "text";
  }
  return "text";
}

}  // namespace

boost::json::object outputBlockStartFrame(const OutputBlock& block) {
  return {{"type", "block_start"},
          {"payload", {{"id", block.id}, {"kind", uiKind(block)}}}};
}

boost::json::object outputEventToolStartFrame(const OutputEvent& event) {
  return {{"type", "tool_start"},
          {"payload", {{"id", event.tool.id}, {"name", event.tool.name},
                       {"args", event.tool.arguments}}}};
}

boost::json::object outputEventToolEndFrame(const OutputEvent& event) {
  boost::json::object payload{
      {"id", event.tool_id}, {"name", event.tool_name}, {"args", event.arguments},
      {"output", event.output}, {"error", event.error},
      {"duration_ms", event.duration_ms}};
  if (!event.page.is_null()) payload["page"] = event.page;
  if (!event.agent.is_null()) payload["agent"] = event.agent;
  return {{"type", "tool_end"}, {"payload", std::move(payload)}};
}

boost::json::object outputBlockToUi(const OutputBlock& block) {
  const char* kind = uiKind(block);
  if (block.kind == OutputBlock::Kind::kTool) {
    return {{"id", block.id.empty() ? block.tool.id : block.id},
            {"kind", kind},
            {"tool", ToolCallToOutputJson(block.tool)},
            {"status", OutputToolStatusName(block.tool_status)}};
  }
  boost::json::object out{{"id", block.id}, {"kind", kind}, {"text", block.text}};
  if (block.kind == OutputBlock::Kind::kReasoning && !block.signature.empty()) {
    out["signature"] = block.signature;
  }
  return out;
}

}  // namespace pu::serve::detail

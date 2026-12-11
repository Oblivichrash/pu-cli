// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/core/uuid.hpp"
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <boost/json.hpp>

#include "pu/core/json.hpp"

#include "pu/llm/llm_types.hpp"
#include "pu/paging/origin.hpp"

namespace pu::session {

using MessageId = std::string;

inline MessageId NewMessageId() { return uuid::Generate(); }


struct UserPayload {
  std::vector<ContentBlock> content;
};

struct AssistantPayload {
  // The complete model stream in provider order. Text, reasoning and tool
  // calls are peers; request views are derived from these blocks.
  std::vector<OutputBlock> output_blocks;
};

struct SystemPayload {
  std::vector<ContentBlock> content;
};

struct ToolPayload {
  std::string tool_call_id;
  std::string tool_name;
  std::vector<ContentBlock> content;
  std::optional<paging::Origin> origin{};
};

using MessagePayload = std::variant<UserPayload, AssistantPayload, SystemPayload, ToolPayload>;

struct MessageNode {
  MessageId id;
  std::string timestamp;
  MessagePayload payload;
  MessageId parent{};
};

inline MessageNode MakeNode(MessagePayload payload) {
  return MessageNode{NewMessageId(), std::string{}, std::move(payload)};
}

inline bool HasUnfinishedToolCalls(const MessageNode& node) {
  const AssistantPayload* assistant = std::get_if<AssistantPayload>(&node.payload);
  if (assistant == nullptr) return false;
  for (const OutputBlock& block : assistant->output_blocks) {
    if (block.kind == OutputBlock::Kind::kTool &&
        block.tool_status == OutputToolStatus::kPending) {
      return true;
    }
  }
  return false;
}

inline constexpr const char* kCancelledReceipt =
    "The user cancelled the turn before this call ran, so it produced no result. Wait for the "
    "user's next message before deciding whether this call is still worth making";

}  // namespace pu::session

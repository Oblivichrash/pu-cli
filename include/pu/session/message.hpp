// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <boost/json.hpp>

#include "pu/core/json.hpp"
#include "pu/core/base.hpp"
#include "pu/llm/llm_types.hpp"
#include "pu/paging/origin.hpp"

namespace pu::session {

using MessageId = std::string;

inline MessageId NewMessageId() { return uuid::Generate(); }

// The role names a message carries are the protocol's vocabulary and live in `llm_types`, so a
// provider can read them without naming a session. They are in `pu`, which this namespace is
// nested in, so a transcript header sees them without a using-declaration.

struct Reasoning {
  std::string text;
  std::string signature;
  boost::json::value raw;
};

inline boost::json::value ReasoningToJson(const Reasoning& reasoning) {
  boost::json::object out = {{"text", reasoning.text}};
  if (!reasoning.signature.empty()) out["signature"] = reasoning.signature;
  if (!reasoning.raw.is_null()) out["raw"] = reasoning.raw;
  return out;
}

inline Reasoning ReasoningFromJson(const boost::json::value& value) {
  Reasoning reasoning;
  if (value.is_string()) {
    reasoning.text = boost::json::value_to<std::string>(value);
    return reasoning;
  }
  reasoning.text = json::ValueOrDefault<std::string>(value, "text", "");
  reasoning.signature = json::ValueOrDefault<std::string>(value, "signature", "");
  if (json::HasKey(value, "raw")) reasoning.raw = value.at("raw");
  return reasoning;
}

enum class ToolCallStatus {
  kPending,
  kCompleted,
  kInterrupted,
};

inline constexpr const char* kPendingStatusName = "pending";
inline constexpr const char* kCompletedStatusName = "completed";
inline constexpr const char* kInterruptedStatusName = "interrupted";

inline std::string ToolCallStatusName(ToolCallStatus status) {
  switch (status) {
    case ToolCallStatus::kPending:
      return kPendingStatusName;
    case ToolCallStatus::kCompleted:
      return kCompletedStatusName;
    case ToolCallStatus::kInterrupted:
      return kInterruptedStatusName;
  }
  return kPendingStatusName;
}

struct ToolCallRecord {
  std::string id;
  std::string name;
  // The call's arguments, in full. A record is also the thing a person reads back, and a
  // transcript is saved and reloaded, so what is stored here is what happened rather than what
  // one request happened to need.
  boost::json::value arguments;
  ToolCallStatus status = ToolCallStatus::kPending;
};

inline boost::json::value ToolCallToJson(const ToolCallRecord& record) {
  return boost::json::value{
      {"id", record.id},
      {"type", "function"},
      {"function", {{"name", record.name}, {"arguments", record.arguments}}},
  };
}

inline ToolCallRecord ToolCallFromJson(const boost::json::value& call) {
  ToolCallRecord record;
  record.id = json::ValueOrDefault<std::string>(call, "id", "");
  if (!json::HasKey(call, "function")) return record;

  const boost::json::value& function = call.at("function");
  record.name = json::ValueOrDefault<std::string>(function, "name", "");
  record.arguments =
      json::ValueOrDefault<boost::json::value>(function, "arguments", boost::json::object{});
  return record;
}

// What a node says, in the store's own terms.
//
// A message is a block list because a turn may be words and a picture at once, and the store is
// where the conversation lives: a block dropped on the way in is a picture the next turn, the
// next reload and the next reader never see. The bytes stay out of it -- a block names a pager
// buffer -- so this stays a description rather than a copy, and the file it is written to stays
// about the size of the conversation.
struct UserPayload {
  std::vector<ContentBlock> content;
};

struct AssistantPayload {
  std::vector<ContentBlock> content;
  std::vector<Reasoning> reasoning;
  std::vector<ToolCallRecord> tool_calls;
};

struct SystemPayload {
  std::vector<ContentBlock> content;
};

struct ToolPayload {
  std::string tool_call_id;
  std::string tool_name;
  std::vector<ContentBlock> content;
  // Where the result came from, when it is a page: the question, the run, and how late the
  // run was. Read out of `content` once, as the result enters the conversation, because the
  // text does not change afterwards — a projection that parsed it again every turn would be
  // asking a question whose answer it already had.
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
  for (const ToolCallRecord& call : assistant->tool_calls) {
    if (call.status == ToolCallStatus::kPending) return true;
  }
  return false;
}

inline constexpr const char* kCancelledReceipt =
    "The user cancelled the turn before this call ran, so it produced no result. Wait for the "
    "user's next message before deciding whether this call is still worth making";

}  // namespace pu::session

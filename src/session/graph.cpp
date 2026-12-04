// SPDX-License-Identifier: GPL-3.0-only
#include "pu/session/graph.hpp"

#include "pu/core/json.hpp"

namespace pu::session {

namespace {

constexpr const char* kStatusPending = kPendingStatusName;
constexpr const char* kStatusCompleted = kCompletedStatusName;
constexpr const char* kStatusInterrupted = kInterruptedStatusName;

ToolCallStatus StatusFrom(const std::string& name) {
  if (name == kStatusCompleted) return ToolCallStatus::kCompleted;
  if (name == kStatusInterrupted) return ToolCallStatus::kInterrupted;
  return ToolCallStatus::kPending;
}

// A block list, written. The bytes are not in it: a block names a pager buffer, so a saved
// conversation describes what it carried without holding it.
boost::json::array BlocksToJson(const std::vector<ContentBlock>& blocks) {
  boost::json::array out;
  for (const ContentBlock& block : blocks) {
    boost::json::object entry{{"kind", BlockKindName(block.kind)}};
    if (!block.text.empty()) entry["text"] = block.text;
    if (!block.data.empty()) entry["data"] = block.data;
    if (!block.media_type.empty()) entry["media_type"] = block.media_type;
    if (!block.name.empty()) entry["name"] = block.name;
    if (!block.source.empty()) entry["source"] = block.source;
    out.push_back(std::move(entry));
  }
  return out;
}

std::vector<ContentBlock> BlocksFromJson(const boost::json::value& value) {
  std::vector<ContentBlock> blocks;
  if (!value.is_array()) return blocks;
  for (const boost::json::value& entry : value.as_array()) {
    if (!entry.is_object()) continue;
    ContentBlock block;
    block.kind = BlockKindFromName(json::ValueOrDefault<std::string>(entry, "kind", ""));
    block.text = json::ValueOrDefault<std::string>(entry, "text", "");
    block.data = json::ValueOrDefault<std::string>(entry, "data", "");
    block.media_type = json::ValueOrDefault<std::string>(entry, "media_type", "");
    block.name = json::ValueOrDefault<std::string>(entry, "name", "");
    block.source = json::ValueOrDefault<std::string>(entry, "source", "");
    // A block with nothing in it is not a block. An entry that carries neither words nor a
    // payload nor a buffer name is what a hand-edited file leaves behind.
    if (block.text.empty() && block.data.empty() && block.source.empty()) continue;
    blocks.push_back(std::move(block));
  }
  return blocks;
}

boost::json::value SerializeNode(const MessageNode& node) {
  boost::json::object out = {
      {"id", node.id},
      {"timestamp", node.timestamp},
      {"parent", node.parent},
  };

  if (const auto* user = std::get_if<UserPayload>(&node.payload)) {
    out["role"] = kUserRole;
    out["content"] = BlocksToJson(user->content);
  } else if (const auto* assistant = std::get_if<AssistantPayload>(&node.payload)) {
    out["role"] = kAssistantRole;
    out["content"] = BlocksToJson(assistant->content);
    if (!assistant->reasoning.empty()) {
      boost::json::array blocks;
      for (const Reasoning& block : assistant->reasoning) {
        blocks.push_back(ReasoningToJson(block));
      }
      out["reasoning"] = std::move(blocks);
    }
    if (!assistant->tool_calls.empty()) {
      boost::json::array calls;
      for (const ToolCallRecord& record : assistant->tool_calls) {
        calls.push_back(boost::json::value{
            {"id", record.id},
            {"name", record.name},
            {"arguments", record.arguments},
            {"status", ToolCallStatusName(record.status)},
        });
      }
      out["tool_calls"] = std::move(calls);
    }
  } else if (const auto* system = std::get_if<SystemPayload>(&node.payload)) {
    out["role"] = kSystemRole;
    out["content"] = BlocksToJson(system->content);
  } else {
    const auto& receipt = std::get<ToolPayload>(node.payload);
    out["role"] = kToolRole;
    out["content"] = BlocksToJson(receipt.content);
    out["tool_call_id"] = receipt.tool_call_id;
    out["tool_name"] = receipt.tool_name;
    // Stored rather than re-read: the receipt's text is what the model was shown, and the
    // question "which run answered this" was answered when the result arrived. A result that
    // is no page has no origin, and then there is nothing to write.
    if (receipt.origin) out["origin"] = paging::OriginToJson(*receipt.origin);
  }

  return out;
}

bool DeserializeNode(const boost::json::value& value, MessageNode& out) {
  if (!value.is_object()) return false;

  out.id = json::ValueOrDefault<std::string>(value, "id", "");
  if (out.id.empty()) return false;
  out.timestamp = json::ValueOrDefault<std::string>(value, "timestamp", "");
  if (json::HasKey(value, "parent")) {
    if (!value.at("parent").is_string()) return false;
    out.parent = boost::json::value_to<std::string>(value.at("parent"));
  }

  const std::string role = json::ValueOrDefault<std::string>(value, "role", "");
  // Absent rather than empty is a message that says nothing, which some nodes legitimately do.
  const std::vector<ContentBlock> content =
      json::HasKey(value, "content") ? BlocksFromJson(value.at("content"))
                                      : std::vector<ContentBlock>{};

  if (role == kUserRole) {
    UserPayload user;
    user.content = content;
    out.payload = std::move(user);
    return true;
  }
  if (role == kAssistantRole) {
    AssistantPayload assistant;
    assistant.content = content;
    if (json::HasKey(value, "reasoning") && value.at("reasoning").is_array()) {
      for (const boost::json::value& block : value.at("reasoning").as_array()) {
        assistant.reasoning.push_back(ReasoningFromJson(block));
      }
    }
    if (json::HasKey(value, "tool_calls") && value.at("tool_calls").is_array()) {
      for (const boost::json::value& call : value.at("tool_calls").as_array()) {
        ToolCallRecord record;
        record.id = json::ValueOrDefault<std::string>(call, "id", "");
        record.name = json::ValueOrDefault<std::string>(call, "name", "");
        record.arguments =
            json::ValueOrDefault<boost::json::value>(call, "arguments", boost::json::object{});
        record.status = StatusFrom(json::ValueOrDefault<std::string>(call, "status", ""));
        assistant.tool_calls.push_back(std::move(record));
      }
    }
    out.payload = std::move(assistant);
    return true;
  }
  if (role == kSystemRole) {
    SystemPayload system;
    system.content = content;
    out.payload = std::move(system);
    return true;
  }
  if (role == kToolRole) {
    ToolPayload receipt;
    receipt.content = content;
    receipt.tool_call_id = json::ValueOrDefault<std::string>(value, "tool_call_id", "");
    receipt.tool_name = json::ValueOrDefault<std::string>(value, "tool_name", "");
    if (json::HasKey(value, "origin")) receipt.origin = paging::OriginFromJson(value.at("origin"));
    out.payload = std::move(receipt);
    return true;
  }
  return false;
}

}  // namespace

boost::json::value MessageGraph::Serialize() const {
  boost::json::array nodes;
  for (const auto& [id, node] : nodes_) nodes.push_back(SerializeNode(node));

  return boost::json::value{
      {"nodes", std::move(nodes)},
      {"leaf", leaf_},
  };
}

bool MessageGraph::Deserialize(const boost::json::value& value, MessageGraph& out) {
  if (!json::HasKey(value, "nodes") || !value.at("nodes").is_array()) return false;
  if (!json::HasKey(value, "leaf") || !value.at("leaf").is_string()) return false;

  MessageGraph graph;
  for (const boost::json::value& entry : value.at("nodes").as_array()) {
    MessageNode node;
    if (!DeserializeNode(entry, node)) return false;
    if (!graph.nodes_.emplace(node.id, std::move(node)).second) return false;
  }

  const MessageId leaf = boost::json::value_to<std::string>(value.at("leaf"));
  if (!leaf.empty() && graph.nodes_.find(leaf) == graph.nodes_.end()) return false;

  if (!graph.LinksResolve()) return false;

  graph.leaf_ = leaf;
  out = std::move(graph);
  return true;
}

}  // namespace pu::session

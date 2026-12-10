// SPDX-License-Identifier: GPL-3.0-only
#include "pu/session/request.hpp"

#include <algorithm>
#include <unordered_map>
#include <utility>

#include "pu/paging/paging.hpp"

namespace pu::session {

namespace {

std::unordered_map<const MessageNode*, std::string> SupersededPages(
    const std::vector<const MessageNode*>& chain) {
  std::unordered_map<const MessageNode*, paging::Origin> origins;
  for (const MessageNode* node : chain) {
    const auto* receipt = std::get_if<ToolPayload>(&node->payload);
    if (receipt == nullptr || !receipt->origin) continue;
    origins.emplace(node, *receipt->origin);
  }

  struct Newer {
    std::size_t rank = 0;
    std::string buffer;
  };
  std::unordered_map<std::string, Newer> newer_behind;
  std::unordered_map<const MessageNode*, std::string> superseded_by;
  for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
    const auto origin = origins.find(*it);
    if (origin == origins.end()) continue;
    const paging::Origin& page = origin->second;
    const auto seen = newer_behind.find(page.source);
    if (seen != newer_behind.end() && seen->second.rank > page.rank) {
      superseded_by.emplace(*it, seen->second.buffer);
    }
    auto& newest = newer_behind[page.source];
    if (page.rank > newest.rank) newest = Newer{page.rank, page.buffer};
  }
  return superseded_by;
}

constexpr std::size_t kKeepNewestCursors = 6;

bool IsTombstone(std::string_view content) {
  return content.find("\"elided\":\"tombstone\"") != std::string_view::npos;
}

bool IsSupersededReceipt(std::string_view content) {
  return content.find("\"superseded_by\"") != std::string_view::npos;
}

void TombstoneOldReceipts(std::vector<ChatMessage>& messages) {
  std::vector<std::size_t> superseded_at;
  for (std::size_t i = 0; i < messages.size(); ++i) {
    if (messages[i].role != kToolRole) continue;
    const std::string content = messages[i].Text();
    if (IsTombstone(content) || !IsSupersededReceipt(content)) continue;
    superseded_at.push_back(i);
  }
  if (superseded_at.size() <= kKeepNewestCursors) return;

  const std::size_t tombstone_before = superseded_at.size() - kKeepNewestCursors;
  for (std::size_t k = 0; k < tombstone_before; ++k) {
    ChatMessage& msg = messages[superseded_at[k]];
    const std::string smaller = paging::TombstonedReceipt(msg.Text());
    if (smaller.size() >= msg.Text().size()) continue;
    msg.SetText(smaller);
  }
}

}  // namespace

ChatMessage RenderMessage(const session::MessageNode& node, int position) {
  ChatMessage msg;
  msg.id = position;
  msg.timestamp = node.timestamp;

  if (const auto* user = std::get_if<UserPayload>(&node.payload)) {
    msg.role = kUserRole;
    msg.content = user->content;
  } else if (const auto* assistant = std::get_if<AssistantPayload>(&node.payload)) {
    msg.role = kAssistantRole;
    msg.content = assistant->content;
    for (const Reasoning& block : assistant->reasoning) {
      msg.reasoning.push_back(ReasoningBlock{block.text, block.signature});
    }
    if (assistant->output_blocks) msg.output_blocks = *assistant->output_blocks;
    if (!assistant->tool_calls.empty()) {
      boost::json::array calls;
      for (const ToolCallRecord& record : assistant->tool_calls) {
        calls.push_back(ToolCallToJson(record));
      }
      msg.tool_calls = std::move(calls);
    }
  } else if (const auto* system = std::get_if<SystemPayload>(&node.payload)) {
    msg.role = kSystemRole;
    msg.content = system->content;
  } else {
    const ToolPayload& receipt = std::get<ToolPayload>(node.payload);
    msg.role = kToolRole;
    msg.content = receipt.content;
    msg.tool_name = receipt.tool_name;
    msg.tool_call_id = receipt.tool_call_id;
  }

  return msg;
}

std::vector<ChatMessage> BuildRequestPath(const session::MessageGraph& graph,
                                          const RequestInputs& inputs) {
  std::vector<ChatMessage> messages;

  std::string system_text = inputs.system_prompt;
  if (!inputs.environment.empty()) {
    if (!system_text.empty()) system_text += "\n\n";
    system_text += inputs.environment;
  }
  if (!system_text.empty()) {
    ChatMessage system;
    system.role = kSystemRole;
    system.SetText(std::move(system_text));
    messages.push_back(std::move(system));
  }

  int position = static_cast<int>(messages.size()) + 1;

  const std::vector<const MessageNode*> chain = graph.Chain();
  const auto superseded_by = SupersededPages(chain);
  messages.reserve(messages.size() + chain.size());

  for (const MessageNode* node : chain) {
    ChatMessage msg = RenderMessage(*node, position++);
    const auto replaced = superseded_by.find(node);
    if (replaced != superseded_by.end()) {
      msg.SetText(paging::SupersededReceipt(msg.Text(), replaced->second));
    }
    messages.push_back(std::move(msg));
  }

  TombstoneOldReceipts(messages);
  return messages;
}

}  // namespace pu::session

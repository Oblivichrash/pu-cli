// SPDX-License-Identifier: GPL-3.0-only
#include "pu/session/error.hpp"
#include <system_error>
#include "pu/session/session.hpp"
#include "pu/core/json.hpp"

#include <algorithm>

#include <memory>


#include "pu/core/http_client.hpp"
#include "pu/core/text.hpp"
#include "pu/llm/llm_provider.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/products/route_adapter.hpp"
#include "pu/core/content.hpp"
#include "pu/session/origin.hpp"


#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace pu {

namespace {

session::MessagePayload ToPayload(const ChatMessage& msg) {
  if (msg.role == kAssistantRole) {
    session::AssistantPayload assistant;
    assistant.output_blocks = msg.output_blocks;
    return assistant;
  }

  if (msg.role == kToolRole) {
    session::ToolPayload receipt;
    receipt.tool_call_id = msg.tool_call_id;
    receipt.tool_name = msg.tool_name;
    receipt.content = msg.content;
    receipt.origin = session::OriginOf(JoinedText(receipt.content));
    return receipt;
  }

  if (msg.role == kSystemRole) {
    session::SystemPayload system;
    system.content = msg.content;
    return system;
  }

  session::UserPayload user;
  user.content = msg.content;
  return user;
}

ChatMessage Normalized(const ChatMessage& msg) {
  bool valid = text::IsValidUtf8(msg.Text()) && text::IsValidUtf8(msg.tool_name) &&
               text::IsValidUtf8(msg.tool_call_id);
  for (const OutputBlock& block : msg.output_blocks) {
    if (!text::IsValidUtf8(block.text) || !text::IsValidUtf8(block.signature)) valid = false;
    if (!text::IsValidUtf8(block.tool.id) || !text::IsValidUtf8(block.tool.name)) valid = false;
  }
  if (valid) return msg;

  ChatMessage clean = msg;
  for (ContentBlock& block : clean.content) {
    if (block.IsText()) block.text = text::SanitizeUtf8(block.text);
    block.media_type = text::SanitizeUtf8(block.media_type);
    block.name = text::SanitizeUtf8(block.name);
    block.source = text::SanitizeUtf8(block.source);
  }
  clean.tool_name = text::SanitizeUtf8(msg.tool_name);
  clean.tool_call_id = text::SanitizeUtf8(msg.tool_call_id);
  for (OutputBlock& block : clean.output_blocks) {
    block.text = text::SanitizeUtf8(block.text);
    block.signature = text::SanitizeUtf8(block.signature);
    block.tool.id = text::SanitizeUtf8(block.tool.id);
    block.tool.name = text::SanitizeUtf8(block.tool.name);
  }
  return clean;
}

std::string CurrentTimestamp() {
  auto now = std::chrono::system_clock::now();
  auto in_time_t = std::chrono::system_clock::to_time_t(now);
  std::ostringstream ss;
  ss << std::put_time(std::gmtime(&in_time_t), "%Y-%m-%dT%H:%M:%SZ");
  return ss.str();
}

}  // namespace

void Conversation::Append(const ChatMessage& msg) {
  const std::string stamp = msg.timestamp.empty() ? CurrentTimestamp() : msg.timestamp;
  graph_.AppendAfterLeaf(ToPayload(Normalized(msg)), stamp);
}

std::vector<ChatMessage> Conversation::History() const {
  std::vector<ChatMessage> history;
  for (const session::MessageNode* node : graph_.Chain()) {
    const ChatMessage rendered = session::RenderMessage(*node, static_cast<int>(history.size()) + 1);
    if (rendered.role == kToolRole && !rendered.tool_call_id.empty() &&
        !std::any_of(history.begin(), history.end(), [&](const ChatMessage& earlier) {
          for (const OutputBlock& block : earlier.output_blocks) {
            if (block.kind == OutputBlock::Kind::kTool &&
                block.tool.id == rendered.tool_call_id) {
              return true;
            }
          }
          return false;
        })) {
      continue;
    }
    history.push_back(rendered);
  }
  return history;
}

bool Conversation::RewindBefore(size_t turn) {
  if (HasPendingToolCalls()) {
    throw std::system_error{session::errc::state_conflict,
        "Cannot rewind while tool calls are pending. "
        "Please let the current tool finish or /clear."};
  }
  const std::vector<const session::MessageNode*> chain = graph_.Chain();
  if (turn < 1 || turn > chain.size()) return false;
  const session::MessageId target = (turn == 1) ? session::MessageId{} : chain[turn - 2]->id;
  return graph_.RewindTo(target);
}

bool Conversation::HasPendingToolCalls() const { return graph_.LeafHasUnfinishedToolCalls(); }

void Conversation::SealInterruptedToolCalls() { graph_.SealInterruptedToolCalls(); }

void Conversation::ClearHistory() { graph_ = session::MessageGraph{}; }

boost::json::value Conversation::Serialize() const {
  boost::json::value j = boost::json::object{};
  j.as_object()["history"] = graph_.Serialize();
  return j;
}

std::shared_ptr<Conversation> Conversation::Deserialize(const boost::json::value& j) {
  auto conversation = std::make_shared<Conversation>();

  if (json::HasKey(j, "history")) {
    if (!session::MessageGraph::Deserialize(j.at("history"), conversation->graph_)) return nullptr;
  }

  return conversation;
}

Session::Session() : conversation_(std::make_shared<Conversation>()), spec_() {}

Session::Session(std::shared_ptr<Conversation> conversation, const SessionSpec& spec)
    : conversation_(std::move(conversation)), spec_(spec) {}

void Session::SetAgent(const std::string& agent_name) {
  if (HasPendingToolCalls()) {
    throw std::system_error{session::errc::state_conflict,
        "Cannot switch agent while tool calls are pending. "
        "Please let the current tool finish or /clear."};
  }
  spec_.agent_name = agent_name;
}

namespace {

std::string ConversationKey(const products::ModelBinding& endpoint) {
  return std::string(products::ProductName(endpoint.product)) + "|" +
         std::string(products::ProtocolName(endpoint.protocol)) + "|" + endpoint.model + "|" +
         endpoint.address;
}

std::int64_t MillisecondsSinceEpoch(std::chrono::system_clock::time_point time) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(time.time_since_epoch()).count();
}

}  // namespace

std::string Session::ConversationIdFor(const products::ModelBinding& endpoint,
                                       std::chrono::system_clock::time_point now) {
  // Only a route that carries per-turn conversation headers needs this state; other
  // products would only gain a map they never read.
  if (!products::RouteAdapterFor(endpoint.product, endpoint.protocol)->MakeRequestStyle("").turn_headers) return {};

  const std::string key = ConversationKey(endpoint);
  const std::int64_t now_ms = MillisecondsSinceEpoch(now);
  const auto it = conversation_ids_.find(key);
  if (it != conversation_ids_.end() && !it->second.id.empty()) {
    const std::int64_t age = now_ms - it->second.updated_at_ms;
    if (age >= 0 && age < std::chrono::duration_cast<std::chrono::milliseconds>(
                                  kConversationIdLifetime).count()) {
      it->second.updated_at_ms = now_ms;
      return it->second.id;
    }
    conversation_ids_.erase(it);
  }

  ConversationIdentity identity{uuid::Generate(), now_ms};
  const std::string id = identity.id;
  conversation_ids_.emplace(key, std::move(identity));
  return id;
}

bool Session::RewindBefore(size_t turn) {
  if (!conversation_->RewindBefore(turn)) return false;
  // The rows past the new leaf belong to turns the conversation no longer answers on.
  std::map<std::string, bool> live;
  for (const session::MessageNode* node : conversation_->Chain()) live[node->id] = true;
  usage_.RetainOnly(live);
  return true;
}

void Session::Clear() {
  conversation_->ClearHistory();
  conversation_ids_.clear();
  usage_.Clear();
}

std::unique_ptr<LLMProvider> Session::CreateProvider(
    const products::ModelBinding& endpoint, std::shared_ptr<pu::http::HttpClient> http,
    std::optional<std::string> conversation_id,
    const std::optional<products::ModelProfile>& profile) const {
  auto provider = llm::CreateProvider(endpoint, std::move(http), profile);
  if (conversation_id && !conversation_id->empty()) {
    provider->SetConversationId(std::move(*conversation_id));
  }
  return provider;
}

boost::json::value Session::Serialize() const {
  boost::json::value j = boost::json::object{};
  j.as_object()["schema_version"] = kSessionSchemaVersion;
  j.as_object()["conversation"] = conversation_->Serialize();
  j.as_object()["session_spec"] = spec_.Serialize();
  if (!conversation_ids_.empty()) {
    boost::json::object ids;
    for (const auto& [key, identity] : conversation_ids_) {
      ids[key] = boost::json::object{{"id", identity.id},
                                     {"updated_at", identity.updated_at_ms}};
    }
    j.as_object()["conversation_ids"] = std::move(ids);
  }

  // The ledger holds a row for exactly the nodes the conversation carries, so a file
  // never stores usage for a turn the conversation no longer has. The in-memory ledger
  // is pruned by the operations that move the chain (Session::RewindBefore, Session::Clear);
  // this filter is what keeps a session assembled any other way from writing stale rows.
  std::map<std::string, bool> live;
  for (const session::MessageNode* node : conversation_->Chain()) live[node->id] = true;
  session::UsageLedger pruned = usage_;
  pruned.RetainOnly(live);
  if (!pruned.Entries().empty()) j.as_object()["usage"] = pruned.Serialize();
  return j;
}

std::unique_ptr<Session> Session::Deserialize(const boost::json::value& j) {
  const bool has_version = json::HasKey(j, "schema_version");
  const int version = json::ValueOrDefault<int>(j, "schema_version", 0);
  if (!has_version || version != kSessionSchemaVersion) return nullptr;

  if (!json::HasKey(j, "conversation") || !json::HasKey(j.at("conversation"), "history") ||
      !j.at("conversation").at("history").is_object()) {
    return nullptr;
  }

  auto conversation = Conversation::Deserialize(j.at("conversation"));
  if (!conversation) return nullptr;

  if (!json::HasKey(j, "session_spec") || !j.at("session_spec").is_object()) {
    return nullptr;
  }
  std::optional<SessionSpec> spec = SessionSpec::Deserialize(j.at("session_spec"));
  if (!spec) return nullptr;

  auto session = std::make_unique<Session>(conversation, *spec);
  if (json::HasKey(j, "usage")) session->Usage() = session::UsageLedger::Deserialize(j.at("usage"));
  if (json::HasKey(j, "conversation_ids") && j.at("conversation_ids").is_object()) {
    for (const auto& member : j.at("conversation_ids").as_object()) {
      if (!member.value().is_object()) continue;
      ConversationIdentity identity;
      identity.id = json::ValueOrDefault<std::string>(member.value(), "id", "");
      identity.updated_at_ms = json::ValueOrDefault<std::int64_t>(member.value(), "updated_at", 0);
      if (!identity.id.empty()) {
        session->conversation_ids_.emplace(std::string(member.key()), std::move(identity));
      }
    }
  }
  return session;
}

}  // namespace pu

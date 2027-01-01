// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>


#include "pu/products/model_binding.hpp"
#include "pu/products/profile.hpp"
#include "pu/session/graph.hpp"
#include "pu/session/usage.hpp"
#include "pu/core/http_client.hpp"
#include "pu/core/json.hpp"
#include "pu/llm/llm_provider.hpp"

namespace pu::session {

inline constexpr const char* kSourceSession = "session";
inline constexpr const char* kSourceAgent = "agent";

struct SettingView {
  std::string name;
  std::string type;
  boost::json::value value;
  std::string source;
  boost::json::value agent_value;
};

using Overrides = boost::json::object;

struct InForce {
  products::ModelBinding model_binding;

  static InForce Resolve(const products::ModelBinding& agent_endpoint,
                         const Overrides& overrides);
};

boost::json::value ParseSetting(const std::string& name, const boost::json::value& raw,
                                const products::ModelBinding& binding,
                                const products::ModelProfile& profile);

std::vector<SettingView> ViewSettings(const products::ModelBinding& agent_endpoint,
                                      const Overrides& overrides);

}  // namespace pu::session

namespace pu {

class Conversation {
 public:
  void Append(const ChatMessage& msg);
  std::vector<ChatMessage> History() const;
  std::vector<const session::MessageNode*> Chain() const { return graph_.Chain(); }
  bool HasPendingToolCalls() const;

  void SealInterruptedToolCalls();

  const session::MessageGraph& Graph() const { return graph_; }

  bool RewindBefore(size_t turn);

  void ClearHistory();

  boost::json::value Serialize() const;
  static std::shared_ptr<Conversation> Deserialize(const boost::json::value& j);

 private:
  session::MessageGraph graph_;
};

struct SessionSpec {
  std::string agent_name;

  session::Overrides overrides;

  std::optional<products::ReasoningEffort> ReasoningEffortOverride() const {
    const auto it = overrides.find("reasoning_effort");
    if (it == overrides.end() || !it->value().is_string()) return std::nullopt;
    return products::ParseReasoningEffort(boost::json::value_to<std::string>(it->value()));
  }

  std::optional<int> ReasoningBudgetOverride() const {
    const auto it = overrides.find("reasoning_budget");
    if (it == overrides.end() || !it->value().is_int64()) return std::nullopt;
    return static_cast<int>(it->value().as_int64());
  }

  boost::json::value Serialize() const {
    boost::json::value jv = {{"agent_name", agent_name}};
    for (const auto& member : overrides) {
      if (member.value().is_null()) continue;
      jv.as_object()[std::string(member.key()) + "_override"] = member.value();
    }
    return jv;
  }

  static std::optional<SessionSpec> Deserialize(const boost::json::value& jv) {
    if (!jv.is_object()) return std::nullopt;

    SessionSpec spec;
    spec.agent_name = json::ValueOrDefault<std::string>(jv, "agent_name", "");
    for (const auto& member : jv.as_object()) {
      const std::string key(member.key());
      constexpr std::string_view kSuffix = "_override";
      if (key.size() <= kSuffix.size()) continue;
      if (key.compare(key.size() - kSuffix.size(), kSuffix.size(), kSuffix) != 0) continue;
      const std::string name = key.substr(0, key.size() - kSuffix.size());
      spec.overrides[name] = member.value();
    }
    return spec;
  }
};

inline constexpr int kSessionSchemaVersion = 15;
inline constexpr std::chrono::hours kConversationIdLifetime{24 * 7};

struct ConversationIdentity {
  std::string id;
  std::int64_t updated_at_ms = 0;
};

struct Continuation {
  std::string response_id;
  std::string fingerprint;
};

class Session {
 public:
  Session();
  Session(std::shared_ptr<Conversation> conversation, const SessionSpec& spec);
  Session(const Session&) = delete;
  Session& operator=(const Session&) = delete;
  Session(Session&&) = default;
  Session& operator=(Session&&) = default;

  Conversation& Messages() { return *conversation_; }
  const Conversation& Messages() const { return *conversation_; }
  SessionSpec& Spec() { return spec_; }
  const SessionSpec& Spec() const { return spec_; }

  session::UsageLedger& Usage() { return usage_; }
  const session::UsageLedger& Usage() const { return usage_; }

  Continuation& ContinuationState() { return continuation_; }

  std::string ConversationIdFor(
      const products::ModelBinding& endpoint,
      std::chrono::system_clock::time_point now = std::chrono::system_clock::now());

  // The conversation and the usage ledger move together: a row exists exactly for a node
  // the chain still carries. These two are the entry points that move the chain, so they
  // are where the ledger is pruned; see docs/runtime.md#what-the-session-keeps.
  bool RewindBefore(size_t turn);
  void Clear();

  void SetAgent(const std::string& agent_name);

  bool HasPendingToolCalls() const { return conversation_->HasPendingToolCalls(); }

  std::unique_ptr<LLMProvider> CreateProvider(
      const products::ModelBinding& endpoint, std::shared_ptr<http::HttpClient> http,
      std::optional<std::string> conversation_id = std::nullopt,
      const std::optional<products::ModelProfile>& profile = std::nullopt) const;

  boost::json::value Serialize() const;
  static std::unique_ptr<Session> Deserialize(const boost::json::value& j);

 private:
  std::shared_ptr<Conversation> conversation_;
  SessionSpec spec_;
  session::UsageLedger usage_;
  Continuation continuation_;
  std::map<std::string, ConversationIdentity> conversation_ids_;
};

}  // namespace pu

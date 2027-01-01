// SPDX-License-Identifier: GPL-3.0-only
#include "pu/session/usage.hpp"

#include <utility>

#include "pu/core/json.hpp"

namespace pu::session {

namespace {

constexpr const char* kNodeKey = "node";
constexpr const char* kDurationMsKey = "duration_ms";
constexpr const char* kRoundsKey = "rounds";
constexpr const char* kPromptKey = "prompt_tokens";
constexpr const char* kRequestKey = "request_tokens";
constexpr const char* kCompletionKey = "completion_tokens";
constexpr const char* kTotalKey = "total_tokens";
constexpr const char* kCachedKey = "cached_tokens";
constexpr const char* kCostKey = "cost";
constexpr const char* kBindingKey = "binding";
constexpr const char* kAgentKey = "agent";
constexpr const char* kProductKey = "product";
constexpr const char* kProtocolKey = "protocol";
constexpr const char* kAddressKey = "address";
constexpr const char* kModelKey = "model";

// A tally goes out keyed by unit, one subtotal per unit it holds: a turn priced in two
// units keeps both rather than losing one to the other's shape.
boost::json::value CostToJson(const CostTally& cost) {
  boost::json::object out;
  for (const auto& [unit, amount] : cost.ByUnit()) out[unit] = amount;
  return out;
}

CostTally CostFromJson(const boost::json::value& j) {
  CostTally cost;
  if (!j.is_object()) return cost;
  for (const auto& [unit, amount] : j.as_object()) {
    if (!amount.is_number()) continue;
    cost.Add(Cost{amount.to_number<double>(), std::string(unit)});
  }
  return cost;
}

}  // namespace

void UsageLedger::Record(const TurnUsage& usage) {
  if (usage.node_id.empty()) return;
  entries_[usage.node_id] = usage;
}

void UsageLedger::RetainOnly(const std::map<std::string, bool>& live_node_ids) {
  for (auto it = entries_.begin(); it != entries_.end();) {
    it = live_node_ids.count(it->first) > 0 ? std::next(it) : entries_.erase(it);
  }
}

void UsageLedger::Clear() { entries_.clear(); }

std::optional<TurnUsage> UsageLedger::For(const std::string& node_id) const {
  const auto it = entries_.find(node_id);
  if (it == entries_.end()) return std::nullopt;
  return it->second;
}

SessionUsageTotal UsageLedger::Total() const {
  SessionUsageTotal total;
  for (const auto& [node_id, usage] : entries_) {
    ++total.turns;
    total.duration_ms += usage.duration_ms;
    total.rounds += usage.rounds;
    total.usage.prompt_tokens += usage.prompt_tokens;
    total.usage.completion_tokens += usage.completion_tokens;
    total.usage.total_tokens += usage.total_tokens;
    total.usage.cached_tokens += usage.cached_tokens;
    if (usage.reasoning_tokens) {
      total.usage.reasoning_tokens =
          total.usage.reasoning_tokens.value_or(0) + *usage.reasoning_tokens;
    }
    if (!usage.cost.Empty()) ++total.priced_turns;
    total.usage.cost.Add(usage.cost);
  }
  return total;
}

boost::json::value UsageLedger::ToJson(const TurnUsage& usage) {
  boost::json::object out{
      {kDurationMsKey, usage.duration_ms},
      {kPromptKey, usage.prompt_tokens},
      {kRequestKey, usage.request_tokens},
      {kCompletionKey, usage.completion_tokens},
      {kTotalKey, usage.total_tokens},
      {kCachedKey, usage.cached_tokens},
      {kRoundsKey, usage.rounds},
      {kBindingKey,
       boost::json::object{{kAgentKey, usage.binding.agent},
                          {kProductKey, usage.binding.product},
                          {kProtocolKey, usage.binding.protocol},
                          {kAddressKey, usage.binding.address},
                          {kModelKey, usage.binding.model}}},
  };
  if (!usage.cost.Empty()) out[kCostKey] = CostToJson(usage.cost);
  if (usage.reasoning_tokens) out["reasoning_tokens"] = *usage.reasoning_tokens;
  if (!usage.unread.is_null()) out["unread"] = usage.unread;
  return out;
}

boost::json::value UsageLedger::ToJson(const SessionUsageTotal& total) {
  boost::json::object out{
      {"turns", total.turns},
      {kDurationMsKey, total.duration_ms},
      {"rounds", total.rounds},
      {kPromptKey, total.usage.prompt_tokens},
      {kCompletionKey, total.usage.completion_tokens},
      {kTotalKey, total.usage.total_tokens},
      {kCachedKey, total.usage.cached_tokens},
      {"priced_turns", total.priced_turns},
  };
  if (!total.usage.cost.Empty()) out[kCostKey] = CostToJson(total.usage.cost);
  return out;
}

boost::json::value UsageLedger::Serialize() const {
  boost::json::object out;
  for (const auto& [node_id, usage] : entries_) {
    boost::json::object entry = ToJson(usage).as_object();
    entry[kNodeKey] = node_id;
    out[node_id] = std::move(entry);
  }
  return out;
}

UsageLedger UsageLedger::Deserialize(const boost::json::value& j) {
  UsageLedger ledger;
  if (!j.is_object()) return ledger;
  for (const auto& [node_id, entry] : j.as_object()) {
    if (!entry.is_object()) continue;
    TurnUsage usage;
    usage.node_id = std::string(node_id);
    usage.duration_ms = json::ValueOrDefault<std::int64_t>(entry, kDurationMsKey, 0);
    usage.rounds = json::ValueOrDefault<int>(entry, kRoundsKey, 0);
    usage.prompt_tokens = json::ValueOrDefault<int>(entry, kPromptKey, 0);
    usage.request_tokens = json::ValueOrDefault<int>(entry, kRequestKey, 0);
    usage.completion_tokens = json::ValueOrDefault<int>(entry, kCompletionKey, 0);
    usage.total_tokens = json::ValueOrDefault<int>(entry, kTotalKey, 0);
    usage.cached_tokens = json::ValueOrDefault<int>(entry, kCachedKey, 0);
    if (json::HasKey(entry, kCostKey)) usage.cost = CostFromJson(entry.at(kCostKey));
    if (json::HasKey(entry, "reasoning_tokens") && entry.at("reasoning_tokens").is_number()) {
      usage.reasoning_tokens = json::ValueOrDefault<int>(entry, "reasoning_tokens", 0);
    }
    if (json::HasKey(entry, "unread") && entry.at("unread").is_object()) {
      usage.unread = entry.at("unread");
    }
    // Which node was answered on is what makes a row meaningful; who answered it is a
    // label, and a product that never named its model still spent the tokens it counted.
    if (json::HasKey(entry, kBindingKey) && entry.at(kBindingKey).is_object()) {
      const auto& binding = entry.at(kBindingKey).as_object();
      usage.binding.agent = json::ValueOrDefault<std::string>(binding, kAgentKey, "");
      usage.binding.product = json::ValueOrDefault<std::string>(binding, kProductKey, "");
      usage.binding.protocol = json::ValueOrDefault<std::string>(binding, kProtocolKey, "");
      usage.binding.address = json::ValueOrDefault<std::string>(binding, kAddressKey, "");
      usage.binding.model = json::ValueOrDefault<std::string>(binding, kModelKey, "");
    }
    ledger.entries_.emplace(usage.node_id, std::move(usage));
  }
  return ledger;
}

}  // namespace pu::session

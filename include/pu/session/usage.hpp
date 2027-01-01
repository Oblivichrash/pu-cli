// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/json.hpp>

#include "pu/core/content.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace pu::session {

struct TurnBinding {
  std::string agent;
  std::string product;
  std::string protocol;
  std::string address;
  std::string model;
};

struct TurnUsage {
  std::string node_id;
  std::int64_t duration_ms = 0;
  int rounds = 0;
  int prompt_tokens = 0;
  int request_tokens = 0;
  int completion_tokens = 0;
  int total_tokens = 0;
  int cached_tokens = 0;
  // What the turn was priced at, by unit. A turn that delegates to a child on another
  // product holds two units, and both survive: see docs/providers.md#usage-and-billing.
  CostTally cost;
  std::optional<int> reasoning_tokens;
  // What the provider sent this turn that no parser read, by dotted path. It is the turn's
  // own record of a product's unmodeled fields, carried for whoever reads the session next.
  boost::json::value unread;
  TurnBinding binding;
};

struct SessionUsageTotal {
  int turns = 0;
  std::int64_t duration_ms = 0;
  int rounds = 0;
  TokenUsage usage;
  int priced_turns = 0;
};

class UsageLedger {
 public:
  void Record(const TurnUsage& usage);
  // Drops every row whose node the conversation no longer holds. The ledger's invariant is
  // that a row exists exactly for a node on the chain, so the operations that move the
  // chain call this rather than leaving it to whoever writes the file.
  void RetainOnly(const std::map<std::string, bool>& live_node_ids);
  void Clear();

  const std::map<std::string, TurnUsage>& Entries() const { return entries_; }
  std::optional<TurnUsage> For(const std::string& node_id) const;

  SessionUsageTotal Total() const;

  static boost::json::value ToJson(const TurnUsage& usage);
  static boost::json::value ToJson(const SessionUsageTotal& total);

  boost::json::value Serialize() const;
  static UsageLedger Deserialize(const boost::json::value& j);

 private:
  std::map<std::string, TurnUsage> entries_;
};

}  // namespace pu::session

// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include "pu/session/usage.hpp"

#include <boost/json.hpp>

using pu::session::TurnUsage;
using pu::session::UsageLedger;
using pu::Cost;

namespace {

TurnUsage Turn(const std::string& node, int prompt, int completion, int total, int cached,
               std::optional<Cost> cost) {
  TurnUsage usage;
  usage.node_id = node;
  usage.rounds = 1;
  usage.prompt_tokens = prompt;
  usage.completion_tokens = completion;
  usage.total_tokens = total;
  usage.cached_tokens = cached;
  usage.cost = cost;
  return usage;
}

}  // namespace

TEST_CASE("A session total sums the counts of every turn", "[usage]") {
  UsageLedger ledger;
  ledger.Record(Turn("a", 100, 10, 110, 40, Cost{0.05, "credits"}));
  ledger.Record(Turn("b", 250, 25, 275, 0, Cost{0.15, "credits"}));

  const auto total = ledger.Total();
  CHECK(total.turns == 2);
  CHECK(total.rounds == 2);
  CHECK(total.prompt_tokens == 350);
  CHECK(total.completion_tokens == 35);
  CHECK(total.total_tokens == 385);
  CHECK(total.cached_tokens == 40);
  CHECK(total.priced_turns == 2);
  REQUIRE(total.cost.has_value());
  CHECK(total.cost->amount == 0.20);
  CHECK(total.cost->unit == "credits");
}

TEST_CASE("A total stops carrying a price when the units disagree", "[usage]") {
  UsageLedger ledger;
  ledger.Record(Turn("a", 10, 1, 11, 0, Cost{0.05, "credits"}));
  ledger.Record(Turn("b", 10, 1, 11, 0, Cost{0.02, "usd"}));

  const auto total = ledger.Total();
  CHECK(total.priced_turns == 2);
  CHECK_FALSE(total.cost.has_value());
  CHECK(total.prompt_tokens == 20);
  CHECK(total.total_tokens == 22);
}

TEST_CASE("A total stops carrying a price when one turn reported none", "[usage]") {
  UsageLedger ledger;
  ledger.Record(Turn("a", 10, 1, 11, 0, Cost{0.05, "credits"}));
  ledger.Record(Turn("b", 10, 1, 11, 0, std::nullopt));

  const auto total = ledger.Total();
  CHECK(total.turns == 2);
  CHECK(total.priced_turns == 1);
  CHECK(total.total_tokens == 22);
  CHECK_FALSE(total.cost.has_value());
}

TEST_CASE("A session with no turns totals to nothing rather than to a price", "[usage]") {
  UsageLedger ledger;
  const auto total = ledger.Total();
  CHECK(total.turns == 0);
  CHECK(total.prompt_tokens == 0);
  CHECK_FALSE(total.cost.has_value());
}

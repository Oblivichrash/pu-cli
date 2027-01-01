// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "pu/session/usage.hpp"

#include <boost/json.hpp>

using pu::session::TurnUsage;
using pu::session::UsageLedger;
using pu::Cost;

namespace {

TurnUsage Turn(const std::string& node, int prompt, int completion, int total, int cached,
               const std::vector<Cost>& costs) {
  TurnUsage usage;
  usage.node_id = node;
  usage.rounds = 1;
  usage.prompt_tokens = prompt;
  usage.completion_tokens = completion;
  usage.total_tokens = total;
  usage.cached_tokens = cached;
  for (const Cost& cost : costs) usage.cost.Add(cost);
  return usage;
}

}  // namespace

TEST_CASE("A session total sums the counts of every turn", "[usage]") {
  UsageLedger ledger;
  ledger.Record(Turn("a", 100, 10, 110, 40, {Cost{0.05, "credits"}}));
  ledger.Record(Turn("b", 250, 25, 275, 0, {Cost{0.15, "credits"}}));

  const auto total = ledger.Total();
  CHECK(total.turns == 2);
  CHECK(total.rounds == 2);
  CHECK(total.usage.prompt_tokens == 350);
  CHECK(total.usage.completion_tokens == 35);
  CHECK(total.usage.total_tokens == 385);
  CHECK(total.usage.cached_tokens == 40);
  CHECK(total.priced_turns == 2);
  REQUIRE(total.usage.cost.ByUnit().size() == 1);
  CHECK(total.usage.cost.ByUnit().at("credits") == 0.20);
}

TEST_CASE("A total keeps one subtotal per unit rather than picking one", "[usage]") {
  UsageLedger ledger;
  ledger.Record(Turn("a", 10, 1, 11, 0, {Cost{0.05, "credits"}}));
  ledger.Record(Turn("b", 10, 1, 11, 0, {Cost{0.02, "usd"}}));
  ledger.Record(Turn("c", 10, 1, 11, 0, {Cost{0.10, "usd"}}));

  const auto total = ledger.Total();
  CHECK(total.priced_turns == 3);
  CHECK(total.usage.prompt_tokens == 30);
  REQUIRE(total.usage.cost.ByUnit().size() == 2);
  CHECK(total.usage.cost.ByUnit().at("credits") == 0.05);
  CHECK(total.usage.cost.ByUnit().at("usd") == Catch::Approx(0.12));
}

TEST_CASE("A turn that reported no price leaves the priced turns' subtotal standing",
          "[usage]") {
  UsageLedger ledger;
  ledger.Record(Turn("a", 10, 1, 11, 0, {Cost{0.05, "credits"}}));
  ledger.Record(Turn("b", 10, 1, 11, 0, {}));

  const auto total = ledger.Total();
  CHECK(total.turns == 2);
  CHECK(total.priced_turns == 1);
  CHECK(total.usage.total_tokens == 22);
  REQUIRE(total.usage.cost.ByUnit().size() == 1);
  CHECK(total.usage.cost.ByUnit().at("credits") == 0.05);
}

TEST_CASE("A price that names no unit is not counted", "[usage]") {
  UsageLedger ledger;
  ledger.Record(Turn("a", 10, 1, 11, 0, {Cost{0.05, ""}}));

  const auto total = ledger.Total();
  CHECK(total.priced_turns == 0);
  CHECK(total.usage.cost.Empty());
}

TEST_CASE("A session with no turns totals to nothing rather than to a price", "[usage]") {
  UsageLedger ledger;
  const auto total = ledger.Total();
  CHECK(total.turns == 0);
  CHECK(total.usage.prompt_tokens == 0);
  CHECK(total.usage.cost.Empty());
}

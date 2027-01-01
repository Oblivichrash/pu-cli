// SPDX-License-Identifier: GPL-3.0-only


#include <catch2/catch_test_macros.hpp>


#include <optional>
#include <string>

#include "pu/core/json.hpp"
#include "pu/session/session.hpp"
#include "pu/session/usage.hpp"

#include "tests/mocks/test_helpers.hpp"

using pu::tests::Append;

namespace {

pu::session::TurnUsage UsageOf(const std::string& node_id, int rounds, int prompt, int completion,
                               int total, int cached, double credit) {
  pu::session::TurnUsage usage;
  usage.node_id = node_id;
  usage.rounds = rounds;
  usage.prompt_tokens = prompt;
  usage.request_tokens = prompt;
  usage.completion_tokens = completion;
  usage.total_tokens = total;
  usage.cached_tokens = cached;
  if (credit > 0.0) usage.cost.Add(pu::Cost{credit, "credits"});
  usage.binding = {"chat", "ollama", "chat-completions", "http://localhost:11434", "test-model"};
  return usage;
}

}  // namespace

TEST_CASE("A recorded turn survives a save and a load", "[session][usage]") {
  pu::Session session;
  Append(session.Messages(), "user", "hello");
  Append(session.Messages(), "assistant", "hi");

  const std::string node = session.Messages().Chain().back()->id;
  pu::session::TurnUsage recorded = UsageOf(node, /*rounds=*/2, /*prompt=*/18232, /*completion=*/204,
                                            /*total=*/18436, /*cached=*/15360, /*credit=*/0.17);
  recorded.request_tokens = 12288;
  session.Usage().Record(recorded);

  auto restored = pu::Session::Deserialize(session.Serialize());
  REQUIRE(restored != nullptr);

  const std::optional<pu::session::TurnUsage> usage = restored->Usage().For(node);
  REQUIRE(usage.has_value());
  REQUIRE(usage->rounds == 2);
  REQUIRE(usage->prompt_tokens == 18232);
  REQUIRE(usage->request_tokens == 12288);
  REQUIRE(usage->completion_tokens == 204);
  REQUIRE(usage->total_tokens == 18436);
  REQUIRE(usage->cached_tokens == 15360);
  REQUIRE(usage->cost.ByUnit().size() == 1);
  REQUIRE(usage->cost.ByUnit().at("credits") == 0.17);
  REQUIRE(usage->binding.agent == "chat");
  REQUIRE(usage->binding.product == "ollama");
  REQUIRE(usage->binding.protocol == "chat-completions");
  REQUIRE(usage->binding.address == "http://localhost:11434");
  REQUIRE(usage->binding.model == "test-model");
}

TEST_CASE("The conversation does not carry the usage with it", "[session][usage]") {
  pu::Session session;
  Append(session.Messages(), "user", "hello");
  Append(session.Messages(), "assistant", "hi");
  const std::size_t before = session.Messages().History().size();

  session.Usage().Record(
      UsageOf(session.Messages().Chain().back()->id, 1, 10, 5, 15, 0, 0.01));

  REQUIRE(session.Messages().History().size() == before);
  REQUIRE(session.Messages().History().back().Text() == "hi");
}

TEST_CASE("A session written before usage was kept still loads", "[session][usage]") {
  pu::Session session;
  Append(session.Messages(), "user", "hello");
  Append(session.Messages(), "assistant", "hi");

  const boost::json::value saved = session.Serialize();
  REQUIRE_FALSE(saved.as_object().contains("usage"));

  auto restored = pu::Session::Deserialize(saved);
  REQUIRE(restored != nullptr);
  REQUIRE(restored->Usage().Entries().empty());
}

TEST_CASE("A rewound turn's cost is dropped, and the rest is kept", "[session][usage]") {
  pu::Session session;
  Append(session.Messages(), "user", "first");
  Append(session.Messages(), "assistant", "one");
  const std::string first = session.Messages().Chain().back()->id;
  session.Usage().Record(UsageOf(first, 1, 100, 10, 110, 0, 0.05));

  Append(session.Messages(), "user", "second");
  Append(session.Messages(), "assistant", "two");
  const std::string second = session.Messages().Chain().back()->id;
  session.Usage().Record(UsageOf(second, 3, 500, 40, 540, 200, 0.20));

  REQUIRE(session.Usage().Entries().size() == 2);

  REQUIRE(session.RewindBefore(4));

  // The row is gone from the ledger the page reads, not only from the file.
  REQUIRE(session.Usage().For(first).has_value());
  REQUIRE_FALSE(session.Usage().For(second).has_value());
  CHECK(session.Usage().Total().priced_turns == 1);
  CHECK(session.Usage().Total().usage.cost.ByUnit().at("credits") == 0.05);

  auto restored = pu::Session::Deserialize(session.Serialize());
  REQUIRE(restored != nullptr);
  REQUIRE(restored->Usage().For(first).has_value());
  REQUIRE_FALSE(restored->Usage().For(second).has_value());
}

TEST_CASE("A turn whose model went unnamed keeps its row through a save and a load",
          "[session][usage]") {
  pu::Session session;
  Append(session.Messages(), "user", "hello");
  Append(session.Messages(), "assistant", "hi");
  const std::string node = session.Messages().Chain().back()->id;

  pu::session::TurnUsage usage = UsageOf(node, 1, 18232, 204, 18436, 15360, 0.17);
  usage.binding.model.clear();
  session.Usage().Record(usage);

  auto restored = pu::Session::Deserialize(session.Serialize());
  REQUIRE(restored != nullptr);
  const std::optional<pu::session::TurnUsage> read = restored->Usage().For(node);
  REQUIRE(read.has_value());
  CHECK(read->prompt_tokens == 18232);
  CHECK(read->cost.ByUnit().at("credits") == 0.17);
}

TEST_CASE("Clearing the conversation clears what it was charged", "[session][usage]") {
  pu::Session session;
  Append(session.Messages(), "user", "first");
  Append(session.Messages(), "assistant", "one");
  session.Usage().Record(UsageOf(session.Messages().Chain().back()->id, 1, 100, 10, 110, 0, 0.05));

  session.Clear();

  CHECK(session.Messages().Chain().empty());
  CHECK(session.Usage().Entries().empty());
  CHECK(session.Usage().Total().turns == 0);
  CHECK_FALSE(session.Serialize().as_object().contains("usage"));
}

TEST_CASE("A ledger reads what it wrote, field by field", "[session][usage]") {
  pu::session::UsageLedger ledger;
  auto first = UsageOf("node-a", 2, 10, 20, 30, 30, 0.5);
  first.duration_ms = 1234;
  first.request_tokens = 7;
  ledger.Record(first);
  ledger.Record(UsageOf("node-b", 1, 1, 2, 3, 3, 0.0));

  const boost::json::value saved = ledger.Serialize();
  REQUIRE(saved.is_object());
  REQUIRE(saved.as_object().size() == 2);

  const pu::session::UsageLedger read = pu::session::UsageLedger::Deserialize(saved);
  REQUIRE(read.Entries().size() == 2);
  REQUIRE(read.For("node-a")->prompt_tokens == 10);
  REQUIRE(read.For("node-a")->request_tokens == 7);
  REQUIRE(read.For("node-a")->total_tokens == 30);
  REQUIRE(read.For("node-a")->duration_ms == 1234);
  REQUIRE(read.For("node-b")->cached_tokens == 3);

  ledger.Record(pu::session::TurnUsage{});
  REQUIRE(ledger.Entries().size() == 2);
}

TEST_CASE("A turn's unread record and reasoning count survive the ledger", "[usage]") {
  pu::session::TurnUsage usage = UsageOf("n1", 1, 10, 5, 15, 0, 0.0);
  usage.reasoning_tokens = 9;
  usage.unread = pu::json::object{
      {"delta.annotations", pu::json::array{}},
      {"choice.finish_reason", "new_reason"},
  };

  const boost::json::value serialized = pu::session::UsageLedger::ToJson(usage);
  REQUIRE(serialized.at("reasoning_tokens") == 9);
  REQUIRE(serialized.at("unread").at("choice.finish_reason") == "new_reason");

  pu::session::UsageLedger ledger;
  ledger.Record(usage);
  const pu::session::UsageLedger read_back = pu::session::UsageLedger::Deserialize(ledger.Serialize());
  const std::optional<pu::session::TurnUsage> entry = read_back.For("n1");
  REQUIRE(entry.has_value());
  REQUIRE(entry->reasoning_tokens.value_or(0) == 9);
  REQUIRE(entry->unread.at("delta.annotations").is_array());
  REQUIRE(entry->unread.at("choice.finish_reason") == "new_reason");
}

TEST_CASE("A turn with nothing unread carries no unread record", "[usage]") {
  pu::session::TurnUsage usage = UsageOf("n2", 1, 10, 5, 15, 0, 0.0);
  const boost::json::value serialized = pu::session::UsageLedger::ToJson(usage);
  REQUIRE_FALSE(serialized.as_object().contains("unread"));
  REQUIRE_FALSE(serialized.as_object().contains("reasoning_tokens"));
}

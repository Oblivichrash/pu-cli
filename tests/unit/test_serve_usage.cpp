// SPDX-License-Identifier: GPL-3.0-only


#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>


#include <string>

#include "pu/core/json.hpp"
#include "pu/session/session.hpp"
#include "pu/session/usage.hpp"
#include "tests/mocks/serve_harness.hpp"
#include "tests/mocks/test_helpers.hpp"

using pu::tests::Append;

TEST_CASE("A stored turn's cost is what the page reads back", "[serve][api][usage]") {
  pu::tests::ServeHarness harness;
  pu::Runtime& runtime = harness.RuntimeRef();
  auto session = runtime.DefaultSession();
  REQUIRE(session != nullptr);
  Append(session->Messages(), "user", "hello");
  Append(session->Messages(), "assistant", "hi");
  const std::string node = session->Messages().Chain().back()->id;

  pu::session::TurnUsage usage;
  usage.node_id = node;
  usage.rounds = 2;
  usage.prompt_tokens = 18232;
  usage.request_tokens = 14336;
  usage.completion_tokens = 204;
  usage.total_tokens = 18436;
  usage.cached_tokens = 15360;
  usage.duration_ms = 1840;
  usage.cost.Add(pu::Cost{0.17, "credits"});
  usage.binding = {"chat", "ollama", "chat-completions", "http://localhost:11434", "test-model"};
  session->Usage().Record(usage);

  const boost::json::value history = boost::json::parse(harness.Client().Get("/api/history")).at("messages");
  REQUIRE(history.is_array());

  bool found = false;
  for (const boost::json::value& item : history.as_array()) {
    if (pu::json::ValueOrDefault<std::string>(item, "role", "") != "assistant") continue;
    const boost::json::value* stored = item.as_object().if_contains("output_blocks");
    if (stored == nullptr || !stored->is_array() || stored->as_array().empty() ||
        pu::json::ValueOrDefault<std::string>(stored->as_array().at(0), "text", "") != "hi") {
      continue;
    }
    found = true;
    REQUIRE(item.as_object().contains("usage"));
    const boost::json::value& cost = item.at("usage");
    REQUIRE(pu::json::ValueOrDefault<int>(cost, "prompt_tokens", 0) == 18232);
    REQUIRE(pu::json::ValueOrDefault<int>(cost, "request_tokens", 0) == 14336);
    REQUIRE(pu::json::ValueOrDefault<int>(cost, "completion_tokens", 0) == 204);
    REQUIRE(pu::json::ValueOrDefault<int>(cost, "total_tokens", 0) == 18436);
    REQUIRE(pu::json::ValueOrDefault<int>(cost, "cached_tokens", 0) == 15360);
    REQUIRE(pu::json::ValueOrDefault<std::int64_t>(cost, "duration_ms", 0) == 1840);
    REQUIRE(cost.as_object().contains("cost"));
    const boost::json::value& price = cost.at("cost");
    REQUIRE(price.as_object().size() == 1);
    REQUIRE(pu::json::ValueOrDefault<double>(price, "credits", 0.0) == 0.17);
    REQUIRE(pu::json::ValueOrDefault<int>(cost, "rounds", 0) == 2);
    REQUIRE(cost.as_object().contains("binding"));
    const boost::json::value& binding = cost.at("binding");
    REQUIRE(pu::json::ValueOrDefault<std::string>(binding, "agent", "") == "chat");
    REQUIRE(pu::json::ValueOrDefault<std::string>(binding, "product", "") == "ollama");
    REQUIRE(pu::json::ValueOrDefault<std::string>(binding, "protocol", "") == "chat-completions");
    REQUIRE(pu::json::ValueOrDefault<std::string>(binding, "address", "") ==
            "http://localhost:11434");
    REQUIRE(pu::json::ValueOrDefault<std::string>(binding, "model", "") == "test-model");
  }
  REQUIRE(found);
}

TEST_CASE("serve API /api/session reports what the conversation has spent",
          "[serve][api][usage]") {
  pu::tests::ServeHarness harness;
  auto client = harness.Client();

  auto session = harness.RuntimeRef().DefaultSession();
  REQUIRE(session != nullptr);
  pu::session::TurnUsage first;
  first.node_id = "turn-1";
  first.rounds = 1;
  first.prompt_tokens = 1000;
  first.completion_tokens = 50;
  first.total_tokens = 1050;
  first.cached_tokens = 400;
  first.duration_ms = 900;
  first.cost.Add(pu::Cost{0.05, "credits"});
  session->Usage().Record(first);

  pu::session::TurnUsage second = first;
  second.node_id = "turn-2";
  second.prompt_tokens = 2000;
  second.total_tokens = 2020;
  second.cost = pu::CostTally{};
  second.cost.Add(pu::Cost{0.10, "credits"});
  session->Usage().Record(second);

  const auto j = boost::json::parse(client.Get("/api/session"));
  REQUIRE(j.at("success") == true);
  const auto& total = j.at("usage_total");
  CHECK(total.at("turns") == 2);
  CHECK(total.at("prompt_tokens") == 3000);
  CHECK(total.at("completion_tokens") == 100);
  CHECK(total.at("total_tokens") == 3070);
  CHECK(total.at("cached_tokens") == 800);
  CHECK(total.at("duration_ms") == 1800);
  CHECK(total.at("priced_turns") == 2);
  REQUIRE(total.as_object().contains("cost"));
  CHECK(total.at("cost").at("credits").as_double() ==
        Catch::Approx(0.15).epsilon(0.000001));

  pu::session::TurnUsage third;
  third.node_id = "turn-3";
  third.prompt_tokens = 500;
  third.total_tokens = 505;
  session->Usage().Record(third);

  const auto after = boost::json::parse(client.Get("/api/session"));
  const auto& after_total = after.at("usage_total");
  CHECK(after_total.at("turns") == 3);
  CHECK(after_total.at("prompt_tokens") == 3500);
  CHECK(after_total.at("total_tokens") == 3575);
  CHECK(after_total.at("priced_turns") == 2);
  // The third turn reported no price, so the total keeps the subtotal of the two that did:
  // one unpriced turn no longer hides what the conversation was charged.
  REQUIRE(after_total.as_object().contains("cost"));
  CHECK(after_total.at("cost").at("credits").as_double() ==
        Catch::Approx(0.15).epsilon(0.000001));
}

TEST_CASE("A turn with no recorded cost carries no usage field", "[serve][api][usage]") {
  pu::tests::ServeHarness harness;
  pu::Runtime& runtime = harness.RuntimeRef();
  auto session = runtime.DefaultSession();
  REQUIRE(session != nullptr);
  Append(session->Messages(), "user", "hello");
  Append(session->Messages(), "assistant", "hi");

  const boost::json::value history = boost::json::parse(harness.Client().Get("/api/history")).at("messages");
  REQUIRE(history.is_array());
  REQUIRE(!history.as_array().empty());
  REQUIRE_FALSE(history.as_array().back().as_object().contains("usage"));
}

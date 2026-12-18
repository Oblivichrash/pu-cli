// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>

#include "pu/session/session.hpp"
#include "tests/mocks/mock_http_client.hpp"
#include "tests/mocks/test_helpers.hpp"

using namespace std::chrono_literals;
using namespace pu;
using namespace pu::tests;

namespace {

products::ModelBinding WorkBuddyBinding(const std::string& model = "hy4flash-free",
                                   const std::string& address = "https://upstream.test/v2") {
  products::ModelBinding cfg;
  cfg.product = products::ProductId::kWorkBuddy;
  cfg.protocol = products::Protocol::kChatCompletions;
  cfg.address = address;
  cfg.model = model;
  cfg.api_key = "test-key";
  return cfg;
}

}  // namespace

TEST_CASE("a conversation id is stable for one endpoint and model", "[session][workbuddy]") {
  Session session;
  const auto now = std::chrono::system_clock::now();
  const products::ModelBinding cfg = WorkBuddyBinding();

  const std::string first = session.ConversationIdFor(cfg, now);
  const std::string second = session.ConversationIdFor(cfg, now + 1h);

  REQUIRE(first.size() == 36);
  REQUIRE(second == first);
}

TEST_CASE("a changed model or address starts a new conversation id", "[session][workbuddy]") {
  Session session;
  const auto now = std::chrono::system_clock::now();
  const products::ModelBinding original = WorkBuddyBinding();

  const std::string original_id = session.ConversationIdFor(original, now);
  const std::string model_id =
      session.ConversationIdFor(WorkBuddyBinding("other-model"), now);
  const std::string address_id = session.ConversationIdFor(
      WorkBuddyBinding("hy4flash-free", "https://other.test/v2"), now);

  REQUIRE(original_id != model_id);
  REQUIRE(original_id != address_id);
  REQUIRE(model_id != address_id);
}

TEST_CASE("an expired conversation id is replaced", "[session][workbuddy]") {
  Session session;
  const auto now = std::chrono::system_clock::now();
  const products::ModelBinding cfg = WorkBuddyBinding();

  const std::string original = session.ConversationIdFor(cfg, now);
  const std::string replaced =
      session.ConversationIdFor(cfg, now + kConversationIdLifetime + 1min);

  REQUIRE(original != replaced);
  REQUIRE(replaced.size() == 36);
}

TEST_CASE("conversation ids survive a save and load", "[session][workbuddy]") {
  Session session;
  const auto now = std::chrono::system_clock::now();
  const products::ModelBinding cfg = WorkBuddyBinding();
  const std::string id = session.ConversationIdFor(cfg, now);

  auto restored = Session::Deserialize(
      boost::json::parse(boost::json::serialize(session.Serialize())));
  REQUIRE(restored != nullptr);
  REQUIRE(restored->ConversationIdFor(cfg, now + 1min) == id);
}

TEST_CASE("clearing history also clears conversation ids", "[session][workbuddy]") {
  Session session;
  const auto now = std::chrono::system_clock::now();
  const products::ModelBinding cfg = WorkBuddyBinding();
  const std::string original = session.ConversationIdFor(cfg, now);

  session.Messages().ClearHistory();
  session.ClearConversationIds();

  REQUIRE(session.ConversationIdFor(cfg, now) != original);
}

TEST_CASE("CreateProvider sends the session's conversation id", "[session][workbuddy]") {
  Session session;
  const products::ModelBinding cfg = WorkBuddyBinding();
  const std::string id = session.ConversationIdFor(cfg);

  auto [http, mock] = MakeMockHttpClient();
  auto provider = session.CreateProvider(cfg, http, id);

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = kUserRole;
  message.SetText("Hello");
  std::vector<ChatMessage> history = {message};
  provider->Chat(ChatRequest(history, {}));

  bool seen = false;
  for (const std::string& header : mock->last_headers) {
    if (header.starts_with("X-Conversation-ID: ")) {
      seen = true;
      CHECK(header.substr(sizeof("X-Conversation-ID: ") - 1) == id);
    }
  }
  CHECK(seen);
}

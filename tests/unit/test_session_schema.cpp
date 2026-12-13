// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/projection.hpp"
#include <catch2/catch_test_macros.hpp>

#include "pu/session/session.hpp"

#include <boost/json.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "tests/mocks/test_helpers.hpp"

using pu::tests::Append;

using namespace pu;

namespace {

boost::json::value FlatMessageList() {
  return boost::json::parse(R"({
    "conversation": {
      "history": [
        {"id": 1, "timestamp": "2026-01-01T00:00:00Z", "role": "user", "content": "hi"}
      ]
    },
    "session_spec": {"agent_name": "chat"}
  })");
}

}  // namespace

TEST_CASE("A session without a version field is refused", "[session][schema]") {
  REQUIRE(Session::Deserialize(FlatMessageList()) == nullptr);
}

TEST_CASE("A session with another version is refused", "[session][schema]") {
  boost::json::value j = FlatMessageList();
  j.as_object()["schema_version"] = kSessionSchemaVersion - 1;
  REQUIRE(Session::Deserialize(j) == nullptr);

  boost::json::value future = FlatMessageList();
  future.as_object()["schema_version"] = kSessionSchemaVersion + 1;
  REQUIRE(Session::Deserialize(future) == nullptr);
}

TEST_CASE("A version alone is not enough without node storage", "[session][schema]") {
  boost::json::value j = FlatMessageList();
  j.as_object()["schema_version"] = kSessionSchemaVersion;
  REQUIRE(Session::Deserialize(j) == nullptr);
}

TEST_CASE("A session written by this version loads", "[session][schema]") {
  Session session;
  Append(session.Messages(), "user", "hello");
  Append(session.Messages(), "assistant", "hi");

  const boost::json::value saved = session.Serialize();
  REQUIRE(saved.at("schema_version") == kSessionSchemaVersion);
  REQUIRE(saved.at("conversation").at("history").is_object());

  auto restored = Session::Deserialize(boost::json::parse(boost::json::serialize(saved)));
  REQUIRE(restored != nullptr);
  REQUIRE(restored->Messages().History().size() == 2);
  REQUIRE(restored->Messages().History()[1].Text() == "hi");
}

TEST_CASE("A payload stores content as one string and reasoning as ordered blocks",
          "[session][schema]") {
  Session session;
  Append(session.Messages(), "user", "hello");

  ChatMessage assistant;
  assistant.role = kAssistantRole;
  assistant.output_blocks = {
      OutputBlock{OutputBlock::Kind::kText, "checking", {}, {}, {}},
      OutputBlock{OutputBlock::Kind::kReasoning, "first", {}, {}, {}},
      OutputBlock{OutputBlock::Kind::kReasoning, "plain", "sig", {}, {}},
  };
  session.Messages().Append(assistant);

  boost::json::value saved = session.Serialize();
  const boost::json::array& nodes =
      saved.at("conversation").at("history").as_object()["nodes"].as_array();
  REQUIRE(nodes.size() == 2);

  const boost::json::value* assistant_node = nullptr;
  for (const boost::json::value& node : nodes) {
    if (!node.as_object().contains("output_blocks")) continue;
    assistant_node = &node;
  }

  REQUIRE(assistant_node != nullptr);
  REQUIRE_FALSE(assistant_node->as_object().contains("content"));
  const boost::json::array& blocks = assistant_node->at("output_blocks").as_array();
  REQUIRE(blocks.size() == 3);
  REQUIRE(blocks[0].at("kind") == "text");
  REQUIRE(boost::json::value_to<std::string>(blocks[0].at("text")) == "checking");
  REQUIRE(blocks[1].at("kind") == "reasoning");
  REQUIRE(boost::json::value_to<std::string>(blocks[1].at("text")) == "first");
  REQUIRE(blocks[2].at("kind") == "reasoning");
  REQUIRE(boost::json::value_to<std::string>(blocks[2].at("text")) == "plain");
  REQUIRE(boost::json::value_to<std::string>(blocks[2].at("signature")) == "sig");
}

TEST_CASE("Interleaved reasoning, text and tools survive a save and load",
          "[session][schema][replay]") {
  Session session;
  Append(session.Messages(), "user", "hello");

  ChatMessage assistant;
  assistant.role = kAssistantRole;
  ToolCall call;
  call.id = "call_1";
  call.name = "bash";
  call.arguments = boost::json::object{{"command", "ls"}};
  assistant.output_blocks = {
      OutputBlock{OutputBlock::Kind::kReasoning, "first thought", {}, {}, {}},
      OutputBlock{OutputBlock::Kind::kTool, {}, {}, call, OutputToolStatus::kPending},
      OutputBlock{OutputBlock::Kind::kText, "first answer", {}, {}, {}},
      OutputBlock{OutputBlock::Kind::kReasoning, "second thought", {}, {}, {}},
      OutputBlock{OutputBlock::Kind::kText, " second", {}, {}, {}},
  };
  session.Messages().Append(assistant);

  const boost::json::value saved = session.Serialize();
  std::unique_ptr<Session> restored = Session::Deserialize(
      boost::json::parse(boost::json::serialize(saved)));
  REQUIRE(restored != nullptr);
  const std::vector<ChatMessage> history = restored->Messages().History();
  REQUIRE(history.size() == 2);
  const std::vector<OutputBlock>& blocks = history[1].output_blocks;
  REQUIRE(blocks.size() == 5);
  CHECK(blocks[0].kind == OutputBlock::Kind::kReasoning);
  CHECK(blocks[0].text == "first thought");
  CHECK(blocks[1].kind == OutputBlock::Kind::kTool);
  CHECK(blocks[1].tool.id == "call_1");
  CHECK(blocks[1].tool.name == "bash");
  CHECK(blocks[2].kind == OutputBlock::Kind::kText);
  CHECK(blocks[2].text == "first answer");
  CHECK(blocks[3].kind == OutputBlock::Kind::kReasoning);
  CHECK(blocks[3].text == "second thought");
  CHECK(blocks[4].kind == OutputBlock::Kind::kText);
  CHECK(blocks[4].text == " second");
  CHECK(history[1].Text() == "first answer second");
}

TEST_CASE("Every role survives a save and load", "[session][schema]") {
  Session session;
  Conversation& ws = session.Messages();

  Append(ws, "user", "question");

  ChatMessage assistant;
  assistant.role = "assistant";
  ToolCall call;
  call.id = "call_1";
  call.name = "ls";
  call.arguments = boost::json::object{{"path", "."}};
  assistant.output_blocks = {
      OutputBlock{OutputBlock::Kind::kText, "checking", {}, {}, {}},
      OutputBlock{OutputBlock::Kind::kReasoning, "because", {}, {}, {}},
      OutputBlock{OutputBlock::Kind::kTool, {}, {}, call, OutputToolStatus::kPending},
  };
  ws.Append(assistant);

  ChatMessage receipt;
  receipt.role = "tool";
  receipt.tool_name = "ls";
  receipt.tool_call_id = "call_1";
  receipt.SetText("file.txt");
  ws.Append(receipt);

  ChatMessage note;
  note.role = "system";
  note.SetText("a note from the caller");
  ws.Append(note);

  auto restored =
      Session::Deserialize(boost::json::parse(boost::json::serialize(session.Serialize())));
  REQUIRE(restored != nullptr);

  const std::vector<ChatMessage> history = restored->Messages().History();
  REQUIRE(history.size() == 4);
  REQUIRE(history[0].role == "user");
  REQUIRE(history[1].role == "assistant");
  REQUIRE(llm::ProjectReasoningText(ReasoningOutputBlocks(history[1].output_blocks)) ==
          "because");
  REQUIRE(pu::ProjectToolCallsJson(history[1].output_blocks)[0].at("function").at("name") == "ls");
  REQUIRE(pu::ProjectToolCallsJson(history[1].output_blocks)[0].at("function").at("arguments").at("path") == ".");
  REQUIRE(history[2].role == "tool");
  REQUIRE(history[2].tool_name == "ls");
  REQUIRE(history[2].tool_call_id == "call_1");
  REQUIRE(history[3].role == "system");
}

TEST_CASE("A tool call keeps its completed status across a save", "[session][schema]") {
  Session session;
  Conversation& ws = session.Messages();

  ChatMessage assistant;
  assistant.role = "assistant";
  ToolCall call;
  call.id = "call_1";
  call.name = "ls";
  call.arguments = boost::json::object{};
  assistant.output_blocks.push_back(
      OutputBlock{OutputBlock::Kind::kTool, {}, {}, call, OutputToolStatus::kPending});
  ws.Append(assistant);

  ChatMessage receipt;
  receipt.role = "tool";
  receipt.tool_call_id = "call_1";
  ws.Append(receipt);
  REQUIRE_FALSE(ws.HasPendingToolCalls());

  auto restored =
      Session::Deserialize(boost::json::parse(boost::json::serialize(session.Serialize())));
  REQUIRE(restored != nullptr);

  REQUIRE_FALSE(restored->Messages().HasPendingToolCalls());
  REQUIRE(restored->Messages().History().size() == 2);
}

TEST_CASE("The parent survives a save and load", "[session][schema]") {
  Session session;
  Conversation& ws = session.Messages();
  Append(ws, "user", "one");
  Append(ws, "assistant", "two");
  Append(ws, "user", "three");

  const boost::json::value saved = session.Serialize();
  const boost::json::array& nodes = saved.at("conversation").at("history").at("nodes").as_array();
  REQUIRE(nodes.size() == 3);

  const auto node_with_text = [&](const std::string& text) -> const boost::json::value& {
    for (const boost::json::value& node : nodes) {
      const char* key = node.as_object().contains("content") ? "content" : "output_blocks";
      const boost::json::array& blocks = node.at(key).as_array();
      for (const boost::json::value& block : blocks) {
        if (boost::json::value_to<std::string>(block.at("text")) == text) return node;
      }
    }
    return nodes.at(0);
  };
  const auto id_of = [](const boost::json::value& node) {
    return boost::json::value_to<std::string>(node.at("id"));
  };

  REQUIRE(boost::json::value_to<std::string>(node_with_text("one").at("parent")).empty());
  REQUIRE(boost::json::value_to<std::string>(node_with_text("two").at("parent")) ==
          id_of(node_with_text("one")));
  REQUIRE(boost::json::value_to<std::string>(node_with_text("three").at("parent")) ==
          id_of(node_with_text("two")));

  auto restored = Session::Deserialize(boost::json::parse(boost::json::serialize(saved)));
  REQUIRE(restored != nullptr);
  const std::vector<ChatMessage> history = restored->Messages().History();
  REQUIRE(history.size() == 3);
  REQUIRE(history[0].Text() == "one");
  REQUIRE(history[1].Text() == "two");
  REQUIRE(history[2].Text() == "three");
}

TEST_CASE("A leaf naming no node is refused", "[session][schema]") {
  Session session;
  Append(session.Messages(), "user", "hello");

  boost::json::value saved = session.Serialize();
  saved.at("conversation").at("history").as_object()["leaf"] = "not-a-node-id";

  REQUIRE(Session::Deserialize(saved) == nullptr);
}

TEST_CASE("A node whose id is not a name is refused", "[session][schema]") {
  Session session;
  Append(session.Messages(), "user", "hello");

  boost::json::value saved = session.Serialize();
  saved.at("conversation").at("history").as_object()["nodes"].as_array().at(0).as_object()["id"] =
      123;

  REQUIRE(Session::Deserialize(saved) == nullptr);
}

TEST_CASE("A parent link has to name a node, and the graph has to be one path",
          "[session][schema]") {
  const auto two_nodes = [] {
    Session session;
    Append(session.Messages(), "user", "one");
    Append(session.Messages(), "assistant", "two");
    return session.Serialize();
  };
  const auto nodes_of = [](boost::json::value& saved) -> boost::json::array& {
    return saved.at("conversation").at("history").as_object()["nodes"].as_array();
  };

  SECTION("a parent that is not a name") {
    boost::json::value saved = two_nodes();
    nodes_of(saved).at(1).as_object()["parent"] = 123;
    REQUIRE(Session::Deserialize(saved) == nullptr);
  }

  SECTION("a parent that names no node") {
    boost::json::value saved = two_nodes();
    nodes_of(saved).at(1).as_object()["parent"] = "not-a-node-id";
    REQUIRE(Session::Deserialize(saved) == nullptr);
  }

  SECTION("a node that is its own parent") {
    boost::json::value saved = two_nodes();
    const std::string id = boost::json::value_to<std::string>(nodes_of(saved).at(0).at("id"));
    nodes_of(saved).at(0).as_object()["parent"] = id;
    REQUIRE(Session::Deserialize(saved) == nullptr);
  }

  SECTION("two nodes pointing at each other") {
    boost::json::value saved = two_nodes();
    const std::string first = boost::json::value_to<std::string>(nodes_of(saved).at(0).at("id"));
    const std::string second = boost::json::value_to<std::string>(nodes_of(saved).at(1).at("id"));
    nodes_of(saved).at(0).as_object()["parent"] = second;
    nodes_of(saved).at(1).as_object()["parent"] = first;
    saved.at("conversation").at("history").as_object()["leaf"] = second;
    REQUIRE(Session::Deserialize(saved) == nullptr);
  }
}

TEST_CASE("A repeated id is refused", "[session][schema]") {
  Session session;
  Append(session.Messages(), "user", "one");
  Append(session.Messages(), "assistant", "two");

  boost::json::value saved = session.Serialize();
  auto& nodes = saved.at("conversation").at("history").as_object()["nodes"].as_array();
  const std::string duplicate = boost::json::value_to<std::string>(nodes.at(0).at("id"));
  nodes.at(1).as_object()["id"] = duplicate;
  saved.at("conversation").at("history").as_object()["leaf"] = duplicate;

  REQUIRE(Session::Deserialize(saved) == nullptr);
}

TEST_CASE("The view follows the parent links, not the order of the file", "[session][schema]") {
  Session session;
  Append(session.Messages(), "user", "one");
  Append(session.Messages(), "assistant", "two");
  Append(session.Messages(), "user", "three");

  boost::json::value saved = session.Serialize();
  auto& nodes = saved.at("conversation").at("history").as_object()["nodes"].as_array();
  std::reverse(nodes.begin(), nodes.end());

  auto restored = Session::Deserialize(saved);
  REQUIRE(restored != nullptr);
  const std::vector<ChatMessage> history = restored->Messages().History();
  REQUIRE(history.size() == 3);
  REQUIRE(history[0].Text() == "one");
  REQUIRE(history[1].Text() == "two");
  REQUIRE(history[2].Text() == "three");
}

TEST_CASE("A version that is not a number is refused", "[session][schema]") {
  Session session;
  Append(session.Messages(), "user", "hello");

  boost::json::value saved = session.Serialize();
  saved.as_object()["schema_version"] = std::to_string(kSessionSchemaVersion);

  REQUIRE(Session::Deserialize(saved) == nullptr);
}

TEST_CASE("A session without a spec section is refused", "[session][schema]") {
  Session session;
  Append(session.Messages(), "user", "hello");

  boost::json::value saved = session.Serialize();
  saved.as_object().erase("session_spec");
  REQUIRE(Session::Deserialize(saved) == nullptr);

  saved.as_object()["session_spec"] = "openai";
  REQUIRE(Session::Deserialize(saved) == nullptr);
}

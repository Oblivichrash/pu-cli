// SPDX-License-Identifier: GPL-3.0-only


#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include "tests/mocks/test_helpers.hpp"

using pu::tests::Append;

#include "pu/session/message.hpp"
#include "pu/session/session.hpp"

namespace {

constexpr const char* kCallId = "call_1";

void AppendAssistantAskingFor(pu::Conversation& conversation, const std::string& call_id) {
  pu::ChatMessage assistant;
  assistant.role = pu::kAssistantRole;
  pu::ToolCall call;
  call.id = call_id;
  call.name = "execute_bash";
  call.arguments = boost::json::object{{"command", "ls"}};
  assistant.output_blocks.push_back(pu::OutputBlock{
      pu::OutputBlock::Kind::kTool, {}, {}, call, pu::OutputToolStatus::kPending});
  conversation.Append(assistant);
}

void AppendStoredToolResult(pu::Conversation& conversation, const std::string& call_id) {
  pu::ChatMessage receipt;
  receipt.role = pu::kToolRole;
  receipt.tool_call_id = call_id;
  receipt.tool_name = "execute_bash";
  receipt.SetText(boost::json::serialize(boost::json::object{{"success", true},
                                                             {"blocked", false},
                                                             {"output", "a.txt\n"},
                                                             {"error", ""},
                                                             {"exit_code", 0}}));
  conversation.Append(receipt);
}

pu::Conversation TurnWithOneCall() {
  pu::Conversation conversation;
  Append(conversation, pu::kUserRole, "list the files");
  AppendAssistantAskingFor(conversation, kCallId);
  AppendStoredToolResult(conversation, kCallId);
  return conversation;
}

}  // namespace

TEST_CASE("A turn that ran a tool is three stored nodes, and the page folds it into one",
          "[transcript]") {
  const pu::Conversation conversation = TurnWithOneCall();

  const std::vector<pu::ChatMessage> history = conversation.History();
  REQUIRE(history.size() == 3);
  REQUIRE(history[0].Text() == "list the files");
  REQUIRE(pu::HasToolCalls(history[1].output_blocks));
  REQUIRE(history[2].role == pu::kToolRole);
  REQUIRE(history[2].tool_call_id == kCallId);
}

TEST_CASE("A receipt whose call left the chain is not a message of its own", "[transcript]") {
  pu::Conversation conversation;
  Append(conversation, pu::kUserRole, "list the files");
  AppendStoredToolResult(conversation, "call_that_left");

  const std::vector<pu::ChatMessage> history = conversation.History();
  REQUIRE(history.size() == 1);
  REQUIRE(history[0].role == pu::kUserRole);
}

TEST_CASE("A turn survives a save and a load without gaining a copy", "[transcript]") {
  auto restored = pu::Conversation::Deserialize(TurnWithOneCall().Serialize());
  REQUIRE(restored != nullptr);
  REQUIRE(restored->History().size() == 3);

  Append(*restored, pu::kUserRole, "and again");
  REQUIRE(restored->History().size() == 4);
}

TEST_CASE("A save file that names one node twice is refused", "[transcript]") {
  const boost::json::value saved = TurnWithOneCall().Serialize();
  const boost::json::value& nodes = saved.at("history").at("nodes");

  boost::json::array doubled;
  for (const boost::json::value& node : nodes.as_array()) doubled.push_back(node);
  doubled.push_back(doubled.front());

  boost::json::object broken_history = saved.at("history").as_object();
  broken_history["nodes"] = std::move(doubled);
  boost::json::object broken = saved.as_object();
  broken["history"] = std::move(broken_history);

  REQUIRE(pu::Conversation::Deserialize(broken) == nullptr);
}

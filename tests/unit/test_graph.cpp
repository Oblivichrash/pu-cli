// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include "pu/session/graph.hpp"

#include <string>
#include <vector>

using namespace pu;

namespace {

session::MessagePayload User(const std::string& text) {
  session::UserPayload user;
  user.content = TextContent(text);
  return user;
}

OutputBlock ToolBlock(const std::string& id) {
  ToolCall call;
  call.id = id;
  return OutputBlock{OutputBlock::Kind::kTool, {}, {}, call, OutputToolStatus::kPending};
}

session::MessagePayload Assistant(const std::string& text,
                                  std::vector<OutputBlock> blocks = {}) {
  session::AssistantPayload assistant;
  if (!text.empty()) {
    assistant.output_blocks.push_back(
        OutputBlock{OutputBlock::Kind::kText, text, {}, {}, {}});
  }
  assistant.output_blocks.insert(assistant.output_blocks.end(),
                                 std::make_move_iterator(blocks.begin()),
                                 std::make_move_iterator(blocks.end()));
  return assistant;
}

session::MessagePayload Receipt(const std::string& call_id, const std::string& text = "ok") {
  session::ToolPayload receipt;
  receipt.tool_call_id = call_id;
  receipt.content = TextContent(text);
  return receipt;
}

std::string TextOf(const session::MessageNode& node) {
  if (const auto* user = std::get_if<session::UserPayload>(&node.payload)) {
    return JoinedText(user->content);
  }
  if (const auto* assistant = std::get_if<session::AssistantPayload>(&node.payload)) {
    std::string out;
    for (const OutputBlock& block : assistant->output_blocks) {
      if (block.kind == OutputBlock::Kind::kText) out += block.text;
    }
    return out;
  }
  if (const auto* system = std::get_if<session::SystemPayload>(&node.payload)) {
    return JoinedText(system->content);
  }
  return JoinedText(std::get<session::ToolPayload>(node.payload).content);
}

}  // namespace

TEST_CASE("An appended node links to the previous leaf", "[context][graph]") {
  session::MessageGraph graph;
  REQUIRE(graph.LeafHasUnfinishedToolCalls() == false);

  graph.AppendAfterLeaf(User("first"));
  graph.AppendAfterLeaf(Assistant("second"));

  const std::vector<const session::MessageNode*> chain = graph.Chain();
  REQUIRE(chain.size() == 2);
  REQUIRE(TextOf(*chain[0]) == "first");
  REQUIRE(TextOf(*chain[1]) == "second");
  REQUIRE(chain[0]->parent.empty());
  REQUIRE(chain[1]->parent == chain[0]->id);
  REQUIRE(graph.Size() == 2);
}

TEST_CASE("A receipt completes the record it answers", "[context][graph]") {
  session::MessageGraph graph;
  graph.AppendAfterLeaf(Assistant("", {ToolBlock("call_1")}));

  REQUIRE(graph.LeafHasUnfinishedToolCalls());

  graph.AppendAfterLeaf(Receipt("call_1"));

  const std::vector<const session::MessageNode*> chain = graph.Chain();
  const auto& stored = std::get<session::AssistantPayload>(chain[0]->payload).output_blocks.at(0);
  REQUIRE(stored.tool_status == OutputToolStatus::kCompleted);
}

TEST_CASE("A receipt for another call leaves the record pending", "[context][graph]") {
  session::MessageGraph graph;
  graph.AppendAfterLeaf(Assistant("", {ToolBlock("call_1")}));
  graph.AppendAfterLeaf(Receipt("call_2"));

  const std::vector<const session::MessageNode*> chain = graph.Chain();
  const auto& stored = std::get<session::AssistantPayload>(chain[0]->payload).output_blocks.at(0);
  REQUIRE(stored.tool_status == OutputToolStatus::kPending);
}

TEST_CASE("A receipt completes a record that sits further back", "[context][graph]") {
  session::MessageGraph graph;
  graph.AppendAfterLeaf(Assistant("", {ToolBlock("call_1"), ToolBlock("call_2")}));
  graph.AppendAfterLeaf(Receipt("call_1"));
  graph.AppendAfterLeaf(Receipt("call_2"));

  const auto& blocks = std::get<session::AssistantPayload>(graph.Chain()[0]->payload).output_blocks;
  REQUIRE(blocks.at(0).tool_status == OutputToolStatus::kCompleted);
  REQUIRE(blocks.at(1).tool_status == OutputToolStatus::kCompleted);
}

// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/projection.hpp"
#include <catch2/catch_test_macros.hpp>

#include "pu/core/process.hpp"
#include "pu/paging/paging.hpp"
#include "pu/session/request.hpp"

#include <boost/json.hpp>

#include <string>
#include <vector>

using namespace pu;

namespace {

session::MessageId AppendUser(session::MessageGraph& graph, const std::string& text) {
  session::UserPayload user;
  user.content = TextContent(text);
  return graph.AppendAfterLeaf(std::move(user)).id;
}

OutputBlock ToolBlock(const std::string& id, const std::string& name,
                      boost::json::value arguments) {
  ToolCall call;
  call.id = id;
  call.name = name;
  call.arguments = std::move(arguments);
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

void AssertPairsIntact(const std::vector<ChatMessage>& messages) {
  for (const ChatMessage& msg : messages) {
    if (msg.role != "tool") continue;
    bool answered = false;
    for (const ChatMessage& call : messages) {
      if (!pu::HasToolCalls(call.output_blocks)) continue;
      for (const auto& tc : pu::ProjectToolCallsJson(call.output_blocks)) {
        if (boost::json::value_to<std::string>(tc.at("id")) == msg.tool_call_id) answered = true;
      }
    }
    INFO("orphaned receipt: " << msg.tool_call_id);
    REQUIRE(answered);
  }
  for (const ChatMessage& call : messages) {
    if (!pu::HasToolCalls(call.output_blocks)) continue;
    for (const auto& tc : pu::ProjectToolCallsJson(call.output_blocks)) {
      const std::string id = boost::json::value_to<std::string>(tc.at("id"));
      bool answered = false;
      for (const ChatMessage& msg : messages) {
        if (msg.role == "tool" && msg.tool_call_id == id) answered = true;
      }
      INFO("orphaned call: " << id);
      REQUIRE(answered);
    }
  }
}

}  // namespace

TEST_CASE("The system inputs come before the stored turns", "[request]") {
  session::MessageGraph graph;
  AppendUser(graph, "hello");
  graph.AppendAfterLeaf(Assistant("hi"));

  session::RequestInputs inputs;
  inputs.system_prompt = "be brief";
  inputs.environment = "=== Environment ===";

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, inputs);

  REQUIRE(messages.size() == 3);
  REQUIRE(messages[0].role == "system");
  REQUIRE(messages[0].Text() == "be brief\n\n=== Environment ===");
  REQUIRE(messages[1].role == "user");
  REQUIRE(messages[1].Text() == "hello");
  REQUIRE(messages[2].role == "assistant");
  REQUIRE(messages[2].Text() == "hi");
}

TEST_CASE("Each system input is optional", "[request]") {
  session::MessageGraph graph;
  AppendUser(graph, "hello");

  session::RequestInputs prompt_only;
  prompt_only.system_prompt = "be brief";
  auto messages = session::BuildRequestPath(graph, prompt_only);
  REQUIRE(messages.size() == 2);
  REQUIRE(messages[0].Text() == "be brief");

  session::RequestInputs environment_only;
  environment_only.environment = "=== Environment ===";
  messages = session::BuildRequestPath(graph, environment_only);
  REQUIRE(messages.size() == 2);
  REQUIRE(messages[0].Text() == "=== Environment ===");

  messages = session::BuildRequestPath(graph, session::RequestInputs{});
  REQUIRE(messages.size() == 1);
  REQUIRE(messages[0].role == "user");
}

TEST_CASE("An empty conversation still carries its system inputs", "[request]") {
  const session::MessageGraph graph;

  session::RequestInputs inputs;
  inputs.system_prompt = "be brief";

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, inputs);

  REQUIRE(messages.size() == 1);
  REQUIRE(messages[0].role == "system");
  REQUIRE(messages[0].Text() == "be brief");
}

TEST_CASE("A stored system node is passed through", "[request]") {
  session::MessageGraph graph;
  AppendUser(graph, "one");

  session::SystemPayload note;
  note.content = TextContent("a note from the caller");
  graph.AppendAfterLeaf(std::move(note));

  session::RequestInputs inputs;
  inputs.system_prompt = "be brief";

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, inputs);

  REQUIRE(messages.size() == 3);
  REQUIRE(messages[0].Text() == "be brief");
  REQUIRE(messages[1].Text() == "one");
  REQUIRE(messages[2].Text() == "a note from the caller");
}

TEST_CASE("Tool calls and receipts survive the request view", "[request]") {
  session::MessageGraph graph;
  graph.AppendAfterLeaf(Assistant("checking", {
      OutputBlock{OutputBlock::Kind::kReasoning, "because", {}, {}, {}},
      ToolBlock("call_1", "ls", boost::json::parse(R"({"path":"."})")),
  }));

  session::ToolPayload receipt;
  receipt.tool_call_id = "call_1";
  receipt.tool_name = "ls";
  receipt.content = TextContent("file.txt");
  graph.AppendAfterLeaf(std::move(receipt));

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, {});

  REQUIRE(messages.size() == 2);
  REQUIRE(pu::HasToolCalls(messages[0].output_blocks));
  REQUIRE(llm::ProjectReasoningText(ReasoningOutputBlocks(messages[0].output_blocks)) ==
          "because");
  REQUIRE(pu::ProjectToolCallsJson(messages[0].output_blocks)[0].at("function").at("arguments").at("path") == ".");
  REQUIRE(messages[1].role == "tool");
  REQUIRE(messages[1].tool_name == "ls");
  REQUIRE(messages[1].tool_call_id == "call_1");
}

TEST_CASE("Rendered positions follow the view, not the stored ids", "[request]") {
  session::MessageGraph graph;
  AppendUser(graph, "one");
  graph.AppendAfterLeaf(Assistant("two"));
  AppendUser(graph, "three");

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, {});

  REQUIRE(messages[0].id == 1);
  REQUIRE(messages[1].id == 2);
  REQUIRE(messages[2].id == 3);
}

TEST_CASE("Every stored node reaches the model, with its tool receipt", "[request]") {
  session::MessageGraph graph;
  for (int i = 1; i <= 20; ++i) AppendUser(graph, "msg" + std::to_string(i));

  graph.AppendAfterLeaf(
      Assistant("", {ToolBlock("call_1", "ls", boost::json::parse(R"({"path":"."})"))}));

  session::ToolPayload receipt;
  receipt.tool_call_id = "call_1";
  receipt.tool_name = "ls";
  receipt.content = TextContent("file.txt");
  graph.AppendAfterLeaf(std::move(receipt));

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, {});

  REQUIRE(messages.size() == graph.Size());
  REQUIRE(messages.size() == 22);

  bool call_followed_by_receipt = false;
  for (std::size_t i = 0; i + 1 < messages.size(); ++i) {
    if (pu::HasToolCalls(messages[i].output_blocks) && messages[i + 1].role == "tool" &&
        messages[i + 1].tool_call_id == "call_1") {
      call_followed_by_receipt = true;
    }
  }
  REQUIRE(call_followed_by_receipt);
}

namespace {

std::string PageJson(const std::string& source, const std::string& buffer,
                     const std::string& text, std::size_t rank) {
  core::Verdict verdict;
  verdict.command = "seq 1 3";
  verdict.ok = true;

  core::Extent extent;
  extent.lines = 3;
  extent.bytes = text.size();
  extent.retained = 3;

  const paging::Buffer run(buffer, source, verdict, text, extent, rank);
  const paging::Page page{text, 1, 3, std::nullopt, std::nullopt};

  boost::json::object result{{"success", true},
                             {"blocked", false},
                             {"output", text},
                             {"error", ""},
                             {"exit_code", 0}};
  for (const auto& field : paging::Envelope(run, page)) result[field.key()] = field.value();
  return boost::json::serialize(result);
}

void AppendPage(session::MessageGraph& graph, const std::string& source, const std::string& buffer,
                const std::string& text, std::size_t rank) {
  session::ToolPayload receipt;
  receipt.tool_call_id = "call";
  receipt.tool_name = "execute_bash";
  receipt.content = TextContent(PageJson(source, buffer, text, rank));
  receipt.origin = paging::OriginOf(JoinedText(receipt.content));
  graph.AppendAfterLeaf(std::move(receipt));
}

}  // namespace

TEST_CASE("A page of an older run of one command is replaced by a receipt", "[request]") {
  session::MessageGraph graph;
  AppendPage(graph, "s1", "o1", "line 1 of run one\n", 1);
  AppendPage(graph, "s1", "o2", "line 1 of run two\n", 2);

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, {});
  REQUIRE(messages.size() == 2);

  const boost::json::value older = boost::json::parse(messages[0].Text());
  REQUIRE(boost::json::value_to<std::string>(older.at("output")).empty());
  REQUIRE(boost::json::value_to<std::string>(older.at("superseded_by")) == "o2");
  REQUIRE(older.at("stored").at("printed") == 3);
  REQUIRE(older.at("lines").at("first") == 1);

  REQUIRE(messages[1].Text().find("line 1 of run two") != std::string::npos);
}

TEST_CASE("Two pages of one run are both kept", "[request]") {
  session::MessageGraph graph;
  AppendPage(graph, "s1", "o1", "first page\n", 1);
  AppendPage(graph, "s1", "o1", "second page\n", 1);

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, {});
  REQUIRE(messages.size() == 2);
  REQUIRE(messages[0].Text().find("first page") != std::string::npos);
  REQUIRE(messages[1].Text().find("second page") != std::string::npos);
}

TEST_CASE("Pages of different commands do not replace each other", "[request]") {
  session::MessageGraph graph;
  AppendPage(graph, "s1", "o1", "from ls\n", 1);
  AppendPage(graph, "s2", "o2", "from cat\n", 2);

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, {});
  REQUIRE(messages[0].Text().find("from ls") != std::string::npos);
  REQUIRE(messages[1].Text().find("from cat") != std::string::npos);
}

TEST_CASE("A tool result that is no page is left alone", "[request]") {
  session::MessageGraph graph;
  session::ToolPayload plain;
  plain.tool_call_id = "call";
  plain.tool_name = "write_file";
  plain.content = TextContent(R"({"success":true,"output":"","error":"","exit_code":0})");
  graph.AppendAfterLeaf(std::move(plain));
  AppendPage(graph, "s1", "o1", "from ls\n", 1);

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, {});
  REQUIRE(messages[0].Text().find("\"success\":true") != std::string::npos);
  REQUIRE(messages[0].Text().find("superseded_by") == std::string::npos);
  REQUIRE(messages[1].Text().find("from ls") != std::string::npos);
}

TEST_CASE("A page read after a newer run is not replaced", "[request]") {
  session::MessageGraph graph;
  AppendPage(graph, "s1", "o1", "run one\n", 1);
  AppendPage(graph, "s1", "o2", "run two\n", 2);
  AppendPage(graph, "s1", "o1", "run one, page two\n", 1);

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, {});
  REQUIRE(messages.size() == 3);
  REQUIRE(messages[0].Text().find("superseded_by") != std::string::npos);
  REQUIRE(messages[1].Text().find("run two") != std::string::npos);
  REQUIRE(messages[2].Text().find("run one, page two") != std::string::npos);
}

TEST_CASE("A tombstone keeps the verdict and drops the way to ask for more", "[request]") {
  const std::string page = PageJson("s1", "o1", "line 1 of run one\nline 2\nline 3\n", 1);
  const std::string tombstone = paging::TombstonedReceipt(page);

  const boost::json::value kept = boost::json::parse(tombstone);
  REQUIRE(boost::json::value_to<bool>(kept.at("success")));
  REQUIRE(kept.at("stored").at("printed") == 3);
  REQUIRE(boost::json::value_to<std::string>(kept.at("buffer").at("id")) == "o1");
  REQUIRE(boost::json::value_to<std::string>(kept.at("buffer").at("source")) == "s1");
  REQUIRE(!kept.as_object().contains("page"));
  REQUIRE(!kept.as_object().contains("output"));
  REQUIRE(boost::json::value_to<std::string>(kept.at("elided")) == "tombstone");
  REQUIRE(paging::OriginOf(tombstone).has_value());
  REQUIRE(tombstone.size() < page.size());
}

TEST_CASE("A tombstone of something that is not an envelope is left alone", "[request]") {
  for (const std::string& body : {std::string("plain text"), std::string(""),
                                  std::string("[]")}) {
    REQUIRE(paging::TombstonedReceipt(body) == body);
  }
  const boost::json::value refusal =
      boost::json::parse(paging::TombstonedReceipt(R"({"success":false,"refusal":"no"})"));
  REQUIRE(boost::json::value_to<std::string>(refusal.at("refusal")) == "no");
  REQUIRE(!boost::json::value_to<bool>(refusal.at("success")));
}

namespace {

void AppendCallAndReceipt(session::MessageGraph& graph, int n, const std::string& output) {
  const std::string id = "call_" + std::to_string(n);
  graph.AppendAfterLeaf(
      Assistant("calling", {ToolBlock(id, "execute_bash",
                                       boost::json::parse(R"({"command":"seq"})"))}));

  const std::string source = "s" + std::to_string(n);
  const std::string buffer = "o" + std::to_string(n);
  session::ToolPayload receipt;
  receipt.tool_call_id = id;
  receipt.tool_name = "execute_bash";
  receipt.content = TextContent(PageJson(source, buffer, output, static_cast<std::size_t>(n)));
  receipt.origin = paging::OriginOf(JoinedText(receipt.content));
  graph.AppendAfterLeaf(std::move(receipt));
}

void AppendSupersedingRun(session::MessageGraph& graph, const std::string& source, int n,
                          const std::string& output) {
  const std::string id = "call_" + source + "_" + std::to_string(n);
  graph.AppendAfterLeaf(
      Assistant("calling", {ToolBlock(id, "execute_bash",
                                       boost::json::parse(R"({"command":"seq"})"))}));

  session::ToolPayload receipt;
  receipt.tool_call_id = id;
  receipt.tool_name = "execute_bash";
  receipt.content = TextContent(
      PageJson(source, "b" + std::to_string(n), output, static_cast<std::size_t>(n)));
  receipt.origin = paging::OriginOf(JoinedText(receipt.content));
  graph.AppendAfterLeaf(std::move(receipt));
}

std::string Wide(int lines) {
  std::string text;
  for (int i = 1; i <= lines; ++i) text += "line " + std::to_string(i) + " of the output\n";
  return text;
}

std::vector<std::size_t> ToolPositions(const std::vector<ChatMessage>& messages) {
  std::vector<std::size_t> at;
  for (std::size_t i = 0; i < messages.size(); ++i) {
    if (messages[i].role == "tool") at.push_back(i);
  }
  return at;
}

}  // namespace

TEST_CASE("A request with no supersession is the transcript itself", "[request]") {
  session::MessageGraph graph;
  for (int i = 1; i <= 6; ++i) AppendCallAndReceipt(graph, i, Wide(40));

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, {});
  REQUIRE(messages.size() == graph.Size());
  for (const ChatMessage& msg : messages) {
    REQUIRE(msg.Text().find("tombstone") == std::string::npos);
  }
}

TEST_CASE("Only the newest six superseded results keep a cursor", "[request]") {
  session::MessageGraph graph;
  for (int i = 1; i <= 12; ++i) AppendSupersedingRun(graph, "build", i, Wide(40));

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, {});

  const std::vector<std::size_t> tool_at = ToolPositions(messages);
  REQUIRE(tool_at.size() == 12);

  int superseded = 0;
  int tombstones = 0;
  for (std::size_t i : tool_at) {
    const std::string content = messages[i].Text();
    const bool tombstone = content.find("\"elided\":\"tombstone\"") != std::string::npos;
    const bool superseded_receipt = content.find("\"superseded_by\"") != std::string::npos;
    if (tombstone) ++tombstones;
    if (superseded_receipt) ++superseded;
    REQUIRE_FALSE((tombstone && superseded_receipt));
  }
  REQUIRE(superseded == 6);
  REQUIRE(tombstones == 5);

  REQUIRE(messages[tool_at.back()].Text().find("line 40 of the output") != std::string::npos);
}

TEST_CASE("A tombstone keeps the verdict and drops the cursor", "[request]") {
  session::MessageGraph graph;
  for (int i = 1; i <= 12; ++i) AppendSupersedingRun(graph, "build", i, Wide(40));

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, {});
  const std::vector<std::size_t> tool_at = ToolPositions(messages);
  REQUIRE(tool_at.size() == 12);

  const boost::json::object tombstone = boost::json::parse(messages[tool_at.front()].Text()).as_object();
  REQUIRE(tombstone.contains("elided"));
  REQUIRE(boost::json::value_to<std::string>(tombstone.at("elided")) == "tombstone");
  REQUIRE_FALSE(tombstone.contains("page"));
  REQUIRE_FALSE(tombstone.contains("superseded_by"));
  REQUIRE(tombstone.contains("buffer"));
  REQUIRE(tombstone.at("buffer").as_object().contains("source"));

  const boost::json::object newest = boost::json::parse(messages[tool_at.back()].Text()).as_object();
  REQUIRE_FALSE(newest.contains("elided"));
  REQUIRE(boost::json::value_to<std::string>(newest.at("output"))
              .find("line 40 of the output") != std::string::npos);
}

TEST_CASE("A registry of six or fewer superseded results keeps every cursor", "[request]") {
  session::MessageGraph graph;
  for (int i = 1; i <= 7; ++i) AppendSupersedingRun(graph, "build", i, Wide(400));

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, {});
  for (std::size_t i : ToolPositions(messages)) {
    REQUIRE(messages[i].Text().find("tombstone") == std::string::npos);
  }
}

TEST_CASE("A result that was never superseded is never tombstoned", "[request]") {
  session::MessageGraph graph;
  for (int i = 1; i <= 10; ++i) AppendCallAndReceipt(graph, i, Wide(400));

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, {});
  for (std::size_t i : ToolPositions(messages)) {
    REQUIRE(messages[i].Text().find("tombstone") == std::string::npos);
    REQUIRE(messages[i].Text().find("superseded_by") == std::string::npos);
  }
}

namespace {

std::string AnswerJson(const std::string& source, const std::string& buffer, const std::string& text,
                       std::size_t rank) {
  boost::json::object result{{"success", true},
                             {"blocked", false},
                             {"output", text},
                             {"error", ""},
                             {"exit_code", 0}};
  result["buffer"] =
      boost::json::object{{"id", buffer}, {"source", source}, {"rank", rank}};
  return boost::json::serialize(result);
}

void AppendAnswer(session::MessageGraph& graph, const std::string& source, const std::string& buffer,
                  const std::string& text, std::size_t rank) {
  const std::string id = "ask_" + source + "_" + std::to_string(rank);
  graph.AppendAfterLeaf(
      Assistant("asking", {ToolBlock(id, "ask_dir",
                                      boost::json::parse(R"({"ask":"other"})"))}));

  session::ToolPayload receipt;
  receipt.tool_call_id = id;
  receipt.tool_name = "ask_dir";
  receipt.content = TextContent(AnswerJson(source, buffer, text, rank));
  receipt.origin = paging::OriginOf(JoinedText(receipt.content));
  graph.AppendAfterLeaf(std::move(receipt));
}

}  // namespace

TEST_CASE("A second answer to one question replaces the first", "[request]") {
  session::MessageGraph graph;
  AppendAnswer(graph, "s1", "a1", "the first answer, long enough to matter\n", 1);
  AppendAnswer(graph, "s1", "a2", "the second answer\n", 2);

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, {});

  const std::vector<std::size_t> tool_at = ToolPositions(messages);
  REQUIRE(tool_at.size() == 2);

  const boost::json::value older = boost::json::parse(messages[tool_at[0]].Text());
  REQUIRE(boost::json::value_to<std::string>(older.at("output")).empty());
  REQUIRE(boost::json::value_to<std::string>(older.at("superseded_by")) == "a2");

  REQUIRE(messages[tool_at[1]].Text().find("the second answer") != std::string::npos);
}

TEST_CASE("Answers to two different questions do not replace each other", "[request]") {
  session::MessageGraph graph;
  AppendAnswer(graph, "s1", "a1", "answer about pricing\n", 1);
  AppendAnswer(graph, "s2", "a2", "answer about latency\n", 2);

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, {});

  const std::vector<std::size_t> tool_at = ToolPositions(messages);
  REQUIRE(tool_at.size() == 2);
  REQUIRE(messages[tool_at[0]].Text().find("answer about pricing") != std::string::npos);
  REQUIRE(messages[tool_at[1]].Text().find("answer about latency") != std::string::npos);
}

TEST_CASE("A superseded page is compressed but a conclusion never is", "[request]") {
  session::MessageGraph graph;
  for (int i = 1; i <= 12; ++i) AppendSupersedingRun(graph, "build", i, Wide(80));
  AppendAnswer(graph, "s9", "a9", "the conclusion this turn is about: " + Wide(10), 13);

  const std::vector<ChatMessage> messages = session::BuildRequestPath(graph, {});

  REQUIRE(messages.size() == graph.Size());
  AssertPairsIntact(messages);

  int tombstones = 0;
  for (const ChatMessage& msg : messages) {
    if (msg.role == "tool" && msg.Text().find("\"elided\":\"tombstone\"") != std::string::npos) {
      ++tombstones;
    }
    if (msg.role == "tool" && msg.Text().find("the conclusion this turn is about") != std::string::npos) {
      REQUIRE(msg.Text().find("tombstone") == std::string::npos);
    }
  }
  REQUIRE(tombstones > 0);
}

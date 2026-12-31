// SPDX-License-Identifier: GPL-3.0-only
#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include "pu/llm/projection.hpp"

#include "pu/core/json.hpp"


#include <string>
#include <vector>

using namespace pu;

namespace {

llm::ProviderCapabilities OpenAiLike() {
  return {
      .role_naming = llm::RoleNaming::kAsStored,
      .reasoning_field = "reasoning_content",
      .allows_content_with_tool_calls = false,
      .tool_arguments = llm::ToolArgumentsEncoding::kJsonString,
      .tool_calls_carry_type = true,
      .sends_tool_name = false,
      .omits_empty_tool_call_id = false,
  };
}

llm::ProviderCapabilities OllamaLike() {
  return {
      .role_naming = llm::RoleNaming::kKnownRolesOnly,
      .reasoning_field = "thinking",
      .allows_content_with_tool_calls = true,
      .tool_arguments = llm::ToolArgumentsEncoding::kJsonObject,
      .tool_calls_carry_type = false,
      .sends_tool_name = true,
      .omits_empty_tool_call_id = true,
      .attachments = llm::ProjectionFormat::kOllamaNativeImages,
  };
}

llm::ReasoningEcho EchosWithPlaceholder() { return {true, ""}; }

llm::ReasoningEcho EchosOnly() { return {true, std::nullopt}; }

llm::ReasoningEcho EchosNothing() { return {}; }

ChatMessage Text(const std::string& role, const std::string& content) {
  ChatMessage msg;
  msg.role = role;
  if (role == kAssistantRole) {
    msg.output_blocks.push_back(OutputBlock{OutputBlock::Kind::kText, content, {}, {}, {}});
  } else {
    msg.SetText(content);
  }
  return msg;
}

ChatMessage AssistantWithCall() {
  ChatMessage msg;
  msg.role = "assistant";
  ToolCall call;
  call.id = "call_1";
  call.name = "ls";
  call.arguments = boost::json::parse(R"({"path":"."})");
  msg.output_blocks.push_back(
      OutputBlock{OutputBlock::Kind::kTool, {}, {}, call, OutputToolStatus::kPending});
  return msg;
}

}  // namespace

TEST_CASE("Role naming differs by capability", "[projection]") {
  REQUIRE(boost::json::value_to<std::string>(
              llm::ProjectMessage(Text("assistant", ""), OpenAiLike()).at("role")) == "assistant");
  REQUIRE(boost::json::value_to<std::string>(
              llm::ProjectMessage(Text("assistant", ""), OllamaLike()).at("role")) == "assistant");

  REQUIRE(boost::json::value_to<std::string>(
              llm::ProjectMessage(Text("custom", ""), OpenAiLike()).at("role")) == "custom");
  REQUIRE(boost::json::value_to<std::string>(
              llm::ProjectMessage(Text("custom", ""), OllamaLike()).at("role")) == "user");
}

TEST_CASE("Content beside tool calls follows the capability", "[projection]") {
  const ChatMessage assistant = AssistantWithCall();

  const boost::json::value openai = llm::ProjectMessage(assistant, OpenAiLike());
  REQUIRE(openai.at("content").is_null());

  const boost::json::value ollama = llm::ProjectMessage(assistant, OllamaLike());
  REQUIRE(ollama.at("content").is_string());
  REQUIRE(boost::json::value_to<std::string>(ollama.at("content")).empty());

  const ChatMessage plain = Text("assistant", "hello");
  REQUIRE(boost::json::value_to<std::string>(
              llm::ProjectMessage(plain, OpenAiLike()).at("content")) == "hello");
  REQUIRE(boost::json::value_to<std::string>(
              llm::ProjectMessage(plain, OllamaLike()).at("content")) == "hello");
}

TEST_CASE("Reasoning is echoed as one string where the provider takes text", "[projection]") {
  ChatMessage assistant = Text("assistant", "answer");
  assistant.output_blocks.push_back(OutputBlock{OutputBlock::Kind::kReasoning, "first", {}, {}, {}});
  assistant.output_blocks.push_back(
      OutputBlock{OutputBlock::Kind::kReasoning, "second", "sig", {}, {}});

  const boost::json::value projected =
      llm::ProjectMessage(assistant, OpenAiLike(), {}, EchosOnly());
  REQUIRE(projected.at("reasoning_content").is_string());
  REQUIRE(boost::json::value_to<std::string>(projected.at("reasoning_content")) == "first\nsecond");

  ChatMessage user = Text("user", "question");
  user.output_blocks.push_back(OutputBlock{OutputBlock::Kind::kReasoning, "because", {}, {}, {}});
  REQUIRE_FALSE(json::HasKey(llm::ProjectMessage(user, OpenAiLike(), {}, EchosOnly()),
                             "reasoning_content"));
}

TEST_CASE("A replay that names no reasoning sends none", "[projection]") {
  ChatMessage assistant = Text("assistant", "answer");
  assistant.output_blocks.push_back(OutputBlock{OutputBlock::Kind::kReasoning, "why", {}, {}, {}});

  REQUIRE_FALSE(json::HasKey(llm::ProjectMessage(assistant, OpenAiLike()), "reasoning_content"));
  REQUIRE_FALSE(json::HasKey(
      llm::ProjectMessage(assistant, OpenAiLike(), {}, EchosNothing()), "reasoning_content"));
  REQUIRE_FALSE(json::HasKey(
      llm::ProjectMessage(assistant, OllamaLike(), {}, EchosNothing()), "thinking"));
}

TEST_CASE("A tool call turn that thought nothing still spells an empty reasoning", "[projection]") {
  ChatMessage silent = AssistantWithCall();

  const boost::json::value spelled =
      llm::ProjectMessage(silent, OpenAiLike(), {}, EchosWithPlaceholder());
  REQUIRE(json::HasKey(spelled, "reasoning_content"));
  REQUIRE(boost::json::value_to<std::string>(spelled.at("reasoning_content")).empty());

  REQUIRE_FALSE(json::HasKey(llm::ProjectMessage(silent, OpenAiLike(), {}, EchosOnly()),
                             "reasoning_content"));
}

TEST_CASE("A tool call turn that thought spells its own reasoning", "[projection]") {
  ChatMessage thinking = AssistantWithCall();
  thinking.output_blocks.insert(
      thinking.output_blocks.begin(),
      OutputBlock{OutputBlock::Kind::kReasoning, "picked the directory", {}, {}, {}});

  const boost::json::value projected =
      llm::ProjectMessage(thinking, OpenAiLike(), {}, EchosWithPlaceholder());
  REQUIRE(boost::json::value_to<std::string>(projected.at("reasoning_content")) ==
          "picked the directory");
}

TEST_CASE("Tool call envelope and arguments differ by capability", "[projection]") {
  const ChatMessage assistant = AssistantWithCall();

  const boost::json::value openai = llm::ProjectMessage(assistant, OpenAiLike());
  const boost::json::value& openai_call = openai.at("tool_calls").as_array().at(0);
  REQUIRE(openai_call.at("type") == "function");
  REQUIRE(openai_call.at("function").at("name") == "ls");
  REQUIRE(openai_call.at("function").at("arguments").is_string());
  REQUIRE(boost::json::parse(
              boost::json::value_to<std::string>(openai_call.at("function").at("arguments")))
              .at("path") == ".");

  const boost::json::value ollama = llm::ProjectMessage(assistant, OllamaLike());
  const boost::json::value& ollama_call = ollama.at("tool_calls").as_array().at(0);
  REQUIRE_FALSE(json::HasKey(ollama_call, "type"));
  REQUIRE(ollama_call.at("function").at("name") == "ls");
  REQUIRE(ollama_call.at("function").at("arguments").is_object());
  REQUIRE(ollama_call.at("function").at("arguments").at("path") == ".");
}

TEST_CASE("Arguments already in the target form are left alone", "[projection]") {
  ChatMessage assistant;
  assistant.role = "assistant";
  ToolCall call;
  call.id = "call_1";
  call.name = "ls";
  call.arguments = boost::json::value(R"({"path":"."})");
  assistant.output_blocks.push_back(
      OutputBlock{OutputBlock::Kind::kTool, {}, {}, call, OutputToolStatus::kPending});

  REQUIRE(llm::ProjectMessage(assistant, OllamaLike())
              .at("tool_calls")
              .as_array()
              .at(0)
              .at("function")
              .at("arguments")
              .is_object());
  REQUIRE(llm::ProjectMessage(assistant, OpenAiLike())
              .at("tool_calls")
              .as_array()
              .at(0)
              .at("function")
              .at("arguments")
              .is_string());
}

TEST_CASE("Unparseable arguments survive", "[projection]") {
  ChatMessage assistant;
  assistant.role = "assistant";
  ToolCall call;
  call.id = "call_1";
  call.name = "ls";
  call.arguments = boost::json::value("not json");
  assistant.output_blocks.push_back(
      OutputBlock{OutputBlock::Kind::kTool, {}, {}, call, OutputToolStatus::kPending});

  const boost::json::value projected = llm::ProjectMessage(assistant, OllamaLike());
  REQUIRE(boost::json::value_to<std::string>(
              projected.at("tool_calls").as_array().at(0).at("function").at("arguments")) ==
          "not json");
}

TEST_CASE("A tool call without a nested function passes through", "[projection]") {
  ChatMessage assistant;
  assistant.role = "assistant";
  ToolCall call;
  call.id = "call_1";
  call.name = "flat";
  call.arguments = boost::json::object{};
  assistant.output_blocks.push_back(
      OutputBlock{OutputBlock::Kind::kTool, {}, {}, call, OutputToolStatus::kPending});

  const boost::json::value projected = llm::ProjectMessage(assistant, OllamaLike());
  REQUIRE(projected.at("tool_calls").as_array().at(0).at("function").at("name") == "flat");
}

TEST_CASE("Tool result fields follow the capability", "[projection]") {
  ChatMessage receipt = Text("tool", "done");
  receipt.tool_name = "ls";
  receipt.tool_call_id = "call_1";

  const boost::json::value openai = llm::ProjectMessage(receipt, OpenAiLike());
  REQUIRE_FALSE(json::HasKey(openai, "tool_name"));
  REQUIRE(openai.at("tool_call_id") == "call_1");

  const boost::json::value ollama = llm::ProjectMessage(receipt, OllamaLike());
  REQUIRE(ollama.at("tool_name") == "ls");
  REQUIRE(ollama.at("tool_call_id") == "call_1");

  ChatMessage nameless = Text("tool", "done");
  REQUIRE(llm::ProjectMessage(nameless, OpenAiLike()).at("tool_call_id") == "");
  REQUIRE_FALSE(json::HasKey(llm::ProjectMessage(nameless, OllamaLike()), "tool_call_id"));
}

TEST_CASE("ProjectMessages keeps the conversation order", "[projection]") {
  const std::vector<ChatMessage> history = {
      Text("system", "be brief"),
      Text("user", "one"),
      Text("assistant", "two"),
  };

  const boost::json::array projected = llm::ProjectMessages(history, OpenAiLike());
  REQUIRE(projected.size() == 3);
  REQUIRE(projected.at(0).at("role") == "system");
  REQUIRE(projected.at(1).at("content") == "one");
  REQUIRE(projected.at(2).at("content") == "two");
  REQUIRE(llm::ProjectMessages({}, OpenAiLike()).empty());
}

namespace {

ChatMessage WithPicture(const std::string& source = "a1-p1") {
  ChatMessage msg;
  msg.role = "user";
  msg.content = TextContent("what is this?");
  ContentBlock picture;
  picture.kind = BlockKind::kImage;
  picture.media_type = "image/png";
  picture.name = "shot.png";
  picture.source = source;
  msg.content.push_back(std::move(picture));
  return msg;
}

llm::PayloadLookup StoreOf(const std::string& source, const std::string& bytes) {
  return [source, bytes](const ContentBlock& block) {
    return block.source == source ? bytes : std::string{};
  };
}

}  // namespace

TEST_CASE("A message of words alone stays one string on every protocol", "[projection]") {
  const ChatMessage message = Text("user", "hello");
  for (const auto capabilities : {OpenAiLike(), OllamaLike()}) {
    const boost::json::value projected = llm::ProjectMessage(message, capabilities);
    REQUIRE(projected.at("content").is_string());
    REQUIRE(boost::json::value_to<std::string>(projected.at("content")) == "hello");
  }
}

TEST_CASE("An image becomes an image_url block on the openai protocol", "[projection]") {
  const ChatMessage message = WithPicture();
  const boost::json::value projected =
      llm::ProjectMessage(message, OpenAiLike(), StoreOf("a1-p1", "ABC"));

  REQUIRE(projected.at("content").is_array());
  const boost::json::array& blocks = projected.at("content").as_array();
  REQUIRE(blocks.size() == 2);
  REQUIRE(boost::json::value_to<std::string>(blocks[0].at("type")) == "text");
  REQUIRE(boost::json::value_to<std::string>(blocks[1].at("type")) == "image_url");
  REQUIRE(boost::json::value_to<std::string>(blocks[1].at("image_url").at("url")) ==
          "data:image/png;base64,QUJD");
}

TEST_CASE("An image rides beside the words on the ollama protocol", "[projection]") {
  const ChatMessage message = WithPicture();
  const boost::json::value projected =
      llm::ProjectMessage(message, OllamaLike(), StoreOf("a1-p1", "ABC"));

  REQUIRE(projected.at("content").is_string());
  REQUIRE(boost::json::value_to<std::string>(projected.at("content")) == "what is this?");
  REQUIRE(projected.at("images").is_array());
  REQUIRE(boost::json::value_to<std::string>(projected.at("images").as_array()[0]) == "QUJD");
}

TEST_CASE("A file is refused by a protocol that cannot carry one", "[projection]") {
  ChatMessage message;
  message.role = "user";
  message.content = TextContent("read this");
  ContentBlock file;
  file.kind = BlockKind::kFile;
  file.media_type = "text/plain";
  file.name = "notes.txt";
  file.source = "a1-p1";
  message.content.push_back(std::move(file));

  REQUIRE_THROWS_AS(llm::ProjectMessage(message, OpenAiLike(), StoreOf("a1-p1", "aGk=")),
                    std::system_error);
  REQUIRE_THROWS_AS(llm::ProjectMessage(message, OllamaLike(), StoreOf("a1-p1", "aGk=")),
                    std::system_error);
}

TEST_CASE("A picture whose buffer is gone is refused, not sent empty", "[projection]") {
  const ChatMessage message = WithPicture("a1-p1");
  REQUIRE_THROWS_AS(llm::ProjectMessage(message, OpenAiLike(), StoreOf("other", "ABC")),
                    std::system_error);
}

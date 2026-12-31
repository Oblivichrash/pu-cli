// SPDX-License-Identifier: GPL-3.0-only

#include <functional>
#include "llm/protocols/messages/provider.hpp"


#include "pu/core/json.hpp"
#include "pu/llm/model_factory.hpp"
#include "tests/mocks/provider_harness.hpp"

#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <utility>
#include <vector>

using namespace pu;
using namespace pu::tests;

namespace {

using Harness = ProviderHarness<MessagesProvider, MessagesProvider::Config>;

MessagesProvider::Config RemoteConfig() {
  MessagesProvider::Config config;
  config.model = "claude-sonnet-4-20250514";
  config.api_key = "test-key";
  config.auth = pu::core::AnthropicAuth();
  config.protocol = products::Protocol::kMessages;
  config.address = "https://api.anthropic.com/v1";
  config.max_tokens = 1024;
  return config;
}

void PlayFixture(MockHttpClient& mock, const std::string& name) {
  const std::string chunk = ReadFixture(name);
  mock.simulate_response = [chunk](const std::string&, const std::string&,
                                   const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    cb(const_cast<char*>(chunk.data()), chunk.size());
  };
}

void Play(MockHttpClient& mock, const std::vector<std::string>& events) {
  std::string chunk;
  for (const std::string& event : events) {
    const auto j = boost::json::parse(event);
    const std::string type = boost::json::value_to<std::string>(j.at("type"));
    chunk += "event: " + type + "\n";
    chunk += "data: " + event + "\n\n";
  }
  mock.simulate_response = [chunk](const std::string&, const std::string&,
                                   const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    cb(const_cast<char*>(chunk.data()), chunk.size());
  };
}

bool HasHeader(const std::vector<std::string>& headers, const std::string& wanted) {
  for (const std::string& header : headers) {
    if (header == wanted) return true;
  }
  return false;
}

}  // namespace

TEST_CASE("MessagesProvider sends its key under x-api-key, not as a bearer", "[anthropic]") {
  Harness harness(RemoteConfig());
  harness.Send();

  REQUIRE(HasHeader(harness.Mock().last_headers, "x-api-key: test-key"));
  REQUIRE(HasHeader(harness.Mock().last_headers, "anthropic-version: 2023-06-01"));
  bool has_bearer = false;
  for (const std::string& header : harness.Mock().last_headers) {
    if (header.rfind("Authorization: Bearer", 0) == 0) has_bearer = true;
  }
  REQUIRE_FALSE(has_bearer);
  REQUIRE(harness.Mock().last_url == "https://api.anthropic.com/v1/messages");
}

TEST_CASE("MessagesProvider always sends max_tokens", "[anthropic]") {
  MessagesProvider::Config config = RemoteConfig();
  config.max_tokens = 512;

  Harness harness(std::move(config));
  const auto body = harness.ProbeBody("Hello");

  REQUIRE(body.at("model") == "claude-sonnet-4-20250514");
  REQUIRE(body.at("stream") == true);
  REQUIRE(body.at("max_tokens") == 512);
}

TEST_CASE("MessagesProvider projects content as a block list", "[anthropic]") {
  Harness harness(RemoteConfig());
  const auto body = harness.ProbeBody("Hello");

  const auto& messages = body.at("messages").as_array();
  REQUIRE(messages.size() == 1);
  REQUIRE(messages.front().at("role") == "user");

  const auto& blocks = messages.front().at("content").as_array();
  REQUIRE(blocks.size() == 1);
  REQUIRE(blocks.front().at("type") == "text");
  REQUIRE(blocks.front().at("text") == "Hello");
}

TEST_CASE("MessagesProvider sends the system prompt as a field, not a message", "[anthropic]") {
  Harness harness(RemoteConfig());
  ChatMessage rules;
  rules.id = 1;
  rules.role = "system";
  rules.SetText("These are the rules.");
  ChatMessage hello;
  hello.id = 2;
  hello.role = "user";
  hello.SetText("Hello");
  std::vector<ChatMessage> history = {rules, hello};
  harness->Chat(ChatRequest(history, {}));
  const auto body = harness.Body();

  REQUIRE(body.at("system") == "These are the rules.");
  const auto& messages = body.at("messages").as_array();
  REQUIRE(messages.size() == 1);
  REQUIRE(messages.front().at("role") == "user");
}

TEST_CASE("MessagesProvider turns a tool message into a tool_result block on a user turn",
          "[anthropic]") {
  Harness harness(RemoteConfig());
  ChatMessage read;
  read.id = 1;
  read.role = "user";
  read.SetText("Read the file.");
  ChatMessage contents;
  contents.id = 2;
  contents.role = "tool";
  contents.SetText("int main() {}");
  contents.tool_call_id = "toolu_01";
  std::vector<ChatMessage> history = {read, contents};
  harness->Chat(ChatRequest(history, {}));
  const auto body = harness.Body();

  const auto& messages = body.at("messages").as_array();
  REQUIRE(messages.size() == 2);
  const auto& answer = messages[1];
  REQUIRE(answer.at("role") == "user");
  const auto& block = answer.at("content").as_array().front();
  REQUIRE(block.at("type") == "tool_result");
  REQUIRE(block.at("tool_use_id") == "toolu_01");
  REQUIRE(block.at("content") == "int main() {}");
}

TEST_CASE("MessagesProvider reads a text reply from its block events", "[anthropic][fixture]") {
  Harness harness(RemoteConfig());
  PlayFixture(harness.Mock(), "anthropic-text.sse");

  const ChatResult result = harness.Send();

  REQUIRE(result.Content() == "The capital of France is Paris.");
  REQUIRE(result.finish_reason == "end_turn");
  REQUIRE(result.model == "claude-sonnet-4-20250514");
  REQUIRE(result.usage.has_value());
  REQUIRE(result.usage->prompt_tokens == 14);
  REQUIRE(result.usage->completion_tokens == 11);
  REQUIRE(result.usage->total_tokens == 0);
}

TEST_CASE("MessagesProvider accumulates a tool call from input_json_delta", "[anthropic][fixture]") {
  Harness harness(RemoteConfig());
  PlayFixture(harness.Mock(), "anthropic-tool-use.sse");

  const ChatResult result = harness.Send();

  REQUIRE(result.finish_reason == "tool_use");
  REQUIRE(result.ToolCalls().size() == 1);
  REQUIRE(result.ToolCalls().front().id == "toolu_01");
  REQUIRE(result.ToolCalls().front().name == "read_file");
  REQUIRE(result.ToolCalls().front().arguments.is_object());
  REQUIRE(result.ToolCalls().front().arguments.at("path") == "main.cpp");
}

TEST_CASE("MessagesProvider keeps a thinking block and its signature", "[anthropic][fixture]") {
  Harness harness(RemoteConfig());
  PlayFixture(harness.Mock(), "anthropic-tool-use.sse");

  const ChatResult result = harness.Send();

  const std::vector<const OutputBlock*> reasoning = ReasoningOutputBlocks(result.output_blocks);
  REQUIRE(reasoning.size() == 1);
  REQUIRE(reasoning.front()->text == "Let me check the file.");
  REQUIRE(reasoning.front()->signature == "EqQBCgIYAhIM");
}

TEST_CASE("MessagesProvider stores each thinking block as an ordered peer with its signature",
          "[anthropic][replay]") {
  Harness harness(RemoteConfig());
  Play(harness.Mock(), {
      R"({"type":"content_block_start","index":0,"content_block":{"type":"thinking","thinking":""}})",
      R"({"type":"content_block_delta","index":0,"delta":{"type":"thinking_delta","thinking":"First."}})",
      R"({"type":"content_block_delta","index":0,"delta":{"type":"signature_delta","signature":"sig-1"}})",
      R"({"type":"content_block_stop","index":0})",
      R"({"type":"content_block_start","index":1,"content_block":{"type":"text","text":""}})",
      R"({"type":"content_block_delta","index":1,"delta":{"type":"text_delta","text":"Answer."}})",
      R"({"type":"content_block_stop","index":1})",
      R"({"type":"content_block_start","index":2,"content_block":{"type":"thinking","thinking":""}})",
      R"({"type":"content_block_delta","index":2,"delta":{"type":"thinking_delta","thinking":"Second."}})",
      R"({"type":"content_block_delta","index":2,"delta":{"type":"signature_delta","signature":"sig-2"}})",
      R"({"type":"content_block_stop","index":2})",
      R"({"type":"message_stop"})",
  });

  const ChatResult result = harness.Send();

  REQUIRE(result.output_blocks.size() == 3);
  CHECK(result.output_blocks[0].kind == OutputBlock::Kind::kReasoning);
  CHECK(result.output_blocks[0].text == "First.");
  CHECK(result.output_blocks[0].signature == "sig-1");
  CHECK(result.output_blocks[1].kind == OutputBlock::Kind::kText);
  CHECK(result.output_blocks[1].text == "Answer.");
  CHECK(result.output_blocks[2].kind == OutputBlock::Kind::kReasoning);
  CHECK(result.output_blocks[2].text == "Second.");
  CHECK(result.output_blocks[2].signature == "sig-2");
}

TEST_CASE("MessagesProvider reports each thinking block boundary", "[anthropic]") {
  Harness harness(RemoteConfig());
  Play(harness.Mock(), {
      R"({"type":"content_block_start","index":0,"content_block":{"type":"thinking","thinking":""}})",
      R"({"type":"content_block_delta","index":0,"delta":{"type":"thinking_delta","thinking":"First. "}})",
      R"({"type":"content_block_delta","index":0,"delta":{"type":"thinking_delta","thinking":"still first."}})",
      R"({"type":"content_block_stop","index":0})",
      R"({"type":"content_block_start","index":1,"content_block":{"type":"thinking","thinking":""}})",
      R"({"type":"content_block_delta","index":1,"delta":{"type":"thinking_delta","thinking":"Second."}})",
      R"({"type":"content_block_stop","index":1})",
      R"({"type":"message_stop"})",
  });

  std::vector<pu::OutputEvent> deltas;
  ChatMessage user = Harness::History().front();
  user.SetText("Hi");
  std::vector<ChatMessage> history = {user};
  ChatRequest request(history, {});
  request.on_output = [&](const pu::OutputEvent& event) {
    if (event.kind == pu::OutputEvent::Kind::kReasoning) deltas.push_back(event);
  };
  const ChatResult result = harness->Chat(request);

  REQUIRE(deltas.size() == 3);
  CHECK(deltas[0].starts_block);
  CHECK_FALSE(deltas[1].starts_block);
  CHECK(deltas[2].starts_block);
  const std::vector<const OutputBlock*> reasoning = ReasoningOutputBlocks(result.output_blocks);
  REQUIRE(reasoning.size() == 2);
  CHECK(reasoning[0]->text == "First. still first.");
  CHECK(reasoning[1]->text == "Second.");
}

TEST_CASE("MessagesProvider keeps each signature on its own thinking block", "[anthropic]") {
  Harness harness(RemoteConfig());
  Play(harness.Mock(), {
      R"({"type":"content_block_start","index":0,"content_block":{"type":"thinking","thinking":""}})",
      R"({"type":"content_block_delta","index":0,"delta":{"type":"thinking_delta","thinking":"First."}})",
      R"({"type":"content_block_delta","index":0,"delta":{"type":"signature_delta","signature":"sig-1"}})",
      R"({"type":"content_block_stop","index":0})",
      R"({"type":"content_block_start","index":1,"content_block":{"type":"thinking","thinking":""}})",
      R"({"type":"content_block_delta","index":1,"delta":{"type":"thinking_delta","thinking":"Second."}})",
      R"({"type":"content_block_delta","index":1,"delta":{"type":"signature_delta","signature":"sig-2"}})",
      R"({"type":"content_block_stop","index":1})",
      R"({"type":"message_stop"})",
  });

  const ChatResult result = harness.Send();

  const std::vector<const OutputBlock*> reasoning = ReasoningOutputBlocks(result.output_blocks);
  REQUIRE(reasoning.size() == 2);
  CHECK(reasoning[0]->signature == "sig-1");
  CHECK(reasoning[1]->signature == "sig-2");
}

TEST_CASE("MessagesProvider raises a reply that carries an error event", "[anthropic]") {
  Harness harness(RemoteConfig());
  const std::string chunk =
      "event: error\n"
      "data: {\"type\":\"error\",\"error\":{\"type\":\"overloaded_error\","
      "\"message\":\"Overloaded\"}}\n\n";
  harness.Mock().simulate_response = [chunk](const std::string&, const std::string&,
                                             const std::vector<std::string>&,
                                             std::function<size_t(char*, size_t)> cb) {
    cb(const_cast<char*>(chunk.data()), chunk.size());
  };

  REQUIRE_THROWS_AS(harness.Send(), std::system_error);
}

TEST_CASE("MessagesProvider drops temperature when thinking is on", "[anthropic]") {
  MessagesProvider::Config config = RemoteConfig();
  config.temperature = 0.9f;
  config.reasoning.kind = products::NativeReasoning::Kind::kBudget;
  config.reasoning.budget_tokens = 4096;

  Harness harness(std::move(config));
  const auto body = harness.ProbeBody("Hello");

  REQUIRE_FALSE(body.as_object().contains("temperature"));
  REQUIRE(body.at("thinking").at("type") == "enabled");
  REQUIRE(body.at("thinking").at("budget_tokens") == 4096);
}

TEST_CASE("MessagesProvider sends the budget it is given, unchanged", "[anthropic]") {
  // The api takes an amount, not a rung, so nothing here decides what a level is
  // worth: 3000 is three thousand tokens of thinking, whatever a level would say.
  const auto budget_for = [](int budget) {
    MessagesProvider::Config config = RemoteConfig();
    config.reasoning.kind = products::NativeReasoning::Kind::kBudget;
    config.reasoning.budget_tokens = budget;
    Harness harness(std::move(config));
    return harness.ProbeBody("Hello").at("thinking").at("budget_tokens").as_int64();
  };

  CHECK(budget_for(1) == 1);
  CHECK(budget_for(3000) == 3000);
  CHECK(budget_for(64000) == 64000);
}

TEST_CASE("MessagesProvider sends temperature when thinking is not on", "[anthropic]") {
  MessagesProvider::Config config = RemoteConfig();
  config.temperature = 0.9f;

  Harness harness(std::move(config));
  const auto body = harness.ProbeBody("Hello");

  REQUIRE(body.at("temperature") == 0.9f);
  REQUIRE_FALSE(body.as_object().contains("thinking"));
}

TEST_CASE("MessagesProvider names stop sequences in its own spelling", "[anthropic]") {
  MessagesProvider::Config config = RemoteConfig();
  config.stop = {"END", "STOP"};

  Harness harness(std::move(config));
  const auto body = harness.ProbeBody("Hello");

  const auto& stops = body.at("stop_sequences").as_array();
  REQUIRE(stops.size() == 2);
  REQUIRE(stops[0] == "END");
  REQUIRE(stops[1] == "STOP");
  REQUIRE_FALSE(body.as_object().contains("stop"));
}

TEST_CASE("MessagesProvider sends tools with input_schema and no type wrapper", "[anthropic]") {
  Harness harness(RemoteConfig());
  ChatMessage read;
  read.id = 1;
  read.role = "user";
  read.SetText("Read a file.");
  std::vector<ChatMessage> history = {read};
  std::vector<ToolDefinition> tools = {
      ToolDefinition{"read_file", "Read a file", boost::json::value{{"type", "object"}}},
  };
  harness->Chat(ChatRequest(history, tools));
  const auto body = harness.Body();

  const auto& sent = body.at("tools").as_array();
  REQUIRE(sent.size() == 1);
  REQUIRE(sent.front().at("name") == "read_file");
  REQUIRE(sent.front().at("input_schema").at("type") == "object");
  REQUIRE_FALSE(sent.front().as_object().contains("type"));
  REQUIRE_FALSE(sent.front().as_object().contains("function"));
}

TEST_CASE("A block kind the model does not know rides the turn as data", "[anthropic][unread]") {
  Harness harness(RemoteConfig());
  Play(harness.Mock(), {
      R"({"type":"content_block_start","index":0,"content_block":{"type":"web_search_result","content":[]}})",
      R"({"type":"content_block_stop","index":0})",
      R"({"type":"message_stop"})",
  });

  const ChatResult result = harness.Send();

  REQUIRE(result.unread.at("content_block.type") == "web_search_result");
  REQUIRE(result.unread.at("content_block").is_object());
}
TEST_CASE("MessagesProvider sends text, image and document blocks in one message", "[anthropic]") {
  Harness harness(RemoteConfig());
  ChatMessage message;
  message.id = 1;
  message.role = "user";
  message.content = {
      ContentBlock{BlockKind::kText, "look", {}, {}, {}, {}},
      ContentBlock{BlockKind::kImage, {}, "abc", "image/png", "shot.png", {}},
      ContentBlock{BlockKind::kFile, {}, "xyz", "text/plain", "note.txt", {}},
  };
  const std::vector<ChatMessage> history{message};
  harness->Chat(ChatRequest(history, {}));

  const boost::json::value body = harness.Body();
  const auto& blocks = body.at("messages").as_array().front().at("content").as_array();
  REQUIRE(blocks.size() == 3);
  REQUIRE(blocks[0].at("type") == "text");
  REQUIRE(blocks[0].at("text") == "look");
  REQUIRE(blocks[1].at("type") == "image");
  REQUIRE(blocks[1].at("source").at("media_type") == "image/png");
  REQUIRE(blocks[1].at("source").at("data") == "YWJj");
  REQUIRE(blocks[2].at("type") == "document");
  REQUIRE(blocks[2].at("title") == "note.txt");
  REQUIRE(blocks[2].at("source").at("media_type") == "text/plain");
  REQUIRE(blocks[2].at("source").at("data") == "eHl6");
}
TEST_CASE("An Anthropic binding without a budget sends no reasoning control", "[anthropic]") {
  auto [http, mock] = tests::MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&,
                               std::function<size_t(char*, size_t)> write_cb) {
    const std::string chunk =
        "event: message_stop\n"
        "data: {\"type\":\"message_stop\"}\n\n";
    write_cb(const_cast<char*>(chunk.data()), chunk.size());
  };

  products::ModelBinding binding;
  binding.product = products::ProductId::kAnthropic;
  binding.protocol = products::Protocol::kMessages;
  binding.address = "https://api.anthropic.com/v1";
  binding.model = "claude-test";
  binding.api_key = "test-key";
  auto provider = llm::CreateProvider(binding, http);

  ChatMessage message;
  message.role = "user";
  message.SetText("Hi");
  const std::vector<ChatMessage> history{message};
  provider->Chat(ChatRequest(history, {}));

  const boost::json::value body = boost::json::parse(mock->last_body);
  REQUIRE_FALSE(body.as_object().contains("thinking"));
}

TEST_CASE("The NIM messages route posts Anthropic framing without a reasoning control",
          "[product][nim][anthropic]") {
  auto [http, mock] = tests::MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&,
                               std::function<size_t(char*, size_t)> write_cb) {
    const std::string chunk =
        "event: message_stop\n"
        "data: {\"type\":\"message_stop\"}\n\n";
    write_cb(const_cast<char*>(chunk.data()), chunk.size());
  };

  products::ModelBinding binding;
  binding.product = products::ProductId::kNim;
  binding.protocol = products::Protocol::kMessages;
  binding.address = "https://integrate.api.nvidia.com/v1";
  binding.model = "nim-test";
  binding.api_key = "test-key";
  auto provider = llm::CreateProvider(binding, http);

  ChatMessage message;
  message.role = "user";
  message.SetText("Hi");
  const std::vector<ChatMessage> history{message};
  provider->Chat(ChatRequest(history, {}));

  REQUIRE(mock->last_url == "https://integrate.api.nvidia.com/v1/messages");
  REQUIRE(HasHeader(mock->last_headers, "x-api-key: test-key"));
  REQUIRE(HasHeader(mock->last_headers, "anthropic-version: 2023-06-01"));
  const boost::json::value body = boost::json::parse(mock->last_body);
  REQUIRE_FALSE(body.as_object().contains("thinking"));
}

TEST_CASE("The DeepSeek messages route posts Anthropic framing under /anthropic/v1",
          "[product][deepseek][anthropic]") {
  auto [http, mock] = tests::MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&,
                               std::function<size_t(char*, size_t)> write_cb) {
    const std::string chunk =
        "event: message_stop\n"
        "data: {\"type\":\"message_stop\"}\n\n";
    write_cb(const_cast<char*>(chunk.data()), chunk.size());
  };

  products::ModelBinding binding;
  binding.product = products::ProductId::kDeepSeek;
  binding.protocol = products::Protocol::kMessages;
  binding.address = "https://api.deepseek.com/anthropic/v1";
  binding.model = "deepseek-flash";
  binding.api_key = "test-key";
  binding.reasoning.budget_tokens = 100;
  auto provider = llm::CreateProvider(binding, http);

  ChatMessage message;
  message.role = "user";
  message.SetText("Hi");
  const std::vector<ChatMessage> history{message};
  provider->Chat(ChatRequest(history, {}));

  REQUIRE(mock->last_url == "https://api.deepseek.com/anthropic/v1/messages");
  REQUIRE(HasHeader(mock->last_headers, "x-api-key: test-key"));
  REQUIRE(HasHeader(mock->last_headers, "anthropic-version: 2023-06-01"));
  const boost::json::value body = boost::json::parse(mock->last_body);
  REQUIRE(body.as_object().at("thinking").at("type") == "enabled");
  REQUIRE(body.as_object().at("thinking").at("budget_tokens") == 100);
  REQUIRE_FALSE(body.as_object().contains("temperature"));
}

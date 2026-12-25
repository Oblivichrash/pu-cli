// SPDX-License-Identifier: GPL-3.0-only

#include <functional>
#include "llm/protocols/responses/provider.hpp"


#include "pu/core/json.hpp"
#include "tests/mocks/provider_harness.hpp"

#include "pu/core/status_error.hpp"
#include "pu/llm/error.hpp"
#include "pu/llm/model_factory.hpp"
#include "core/http_error.hpp"
#include "products/support.hpp"
#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <utility>
#include <vector>

using namespace pu;
using namespace pu::tests;

namespace {

using Harness = ProviderHarness<ResponsesProvider, ResponsesProvider::Config>;

ResponsesProvider::Config RemoteConfig() {
  ResponsesProvider::Config config;
  config.model = "gpt-5";
  config.api_key = "test-key";
  config.protocol = products::Protocol::kResponses;
  config.address = "https://api.openai.com/v1";
  return config;
}

void Play(MockHttpClient& mock, const std::vector<std::string>& events) {
  std::string chunk;
  for (const std::string& event : events) chunk += "data: " + event + "\n\n";
  mock.simulate_response = [chunk](const std::string&, const std::string&,
                                   const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    cb(const_cast<char*>(chunk.data()), chunk.size());
  };
}

}  // namespace

TEST_CASE("ResponsesProvider posts a turn to /responses", "[responses]") {
  Harness harness(RemoteConfig());
  harness.Send();

  REQUIRE(harness.Mock().last_url == "https://api.openai.com/v1/responses");
}

TEST_CASE("The DeepSeek responses route posts an effort and no server state",
          "[product][deepseek][responses]") {
  auto [http, mock] = tests::MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&,
                               std::function<size_t(char*, size_t)> write_cb) {
    const std::string chunk =
        "data: " + std::string(
                       R"({"type":"response.completed","response":{"id":"resp_ds","status":"completed"}})") +
        "\n\n";
    write_cb(const_cast<char*>(chunk.data()), chunk.size());
  };

  products::ModelBinding binding;
  binding.product = products::ProductId::kDeepSeek;
  binding.protocol = products::Protocol::kResponses;
  binding.address = "https://api.deepseek.com/v1";
  binding.model = "deepseek-flash";
  binding.api_key = "test-key";
  binding.reasoning.effort = products::ReasoningEffort::kUltra;
  auto provider = llm::CreateProvider(binding, http);

  ChatMessage message;
  message.role = "user";
  message.SetText("Hi");
  const std::vector<ChatMessage> history{message};
  provider->Chat(ChatRequest(history, {}));

  REQUIRE(mock->last_url == "https://api.deepseek.com/v1/responses");
  const boost::json::value body = boost::json::parse(mock->last_body);
  REQUIRE(body.as_object().at("reasoning").at("effort") == "ultra");
}

TEST_CASE("ResponsesProvider sends the system prompt as instructions, not an item",
          "[responses]") {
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

  REQUIRE(body.at("instructions") == "These are the rules.");
  const auto& items = body.at("input").as_array();
  REQUIRE(items.size() == 1);
  REQUIRE(items.front().at("role") == "user");
  REQUIRE(items.front().at("content").as_array().front().at("type") == "input_text");
}

TEST_CASE("ResponsesProvider sends a tool result as a function_call_output item", "[responses]") {
  Harness harness(RemoteConfig());
  ChatMessage ask;
  ask.id = 1;
  ask.role = "user";
  ask.SetText("Read the file.");
  ChatMessage result;
  result.id = 2;
  result.role = "tool";
  result.SetText("int main() {}");
  result.tool_call_id = "call_01";
  std::vector<ChatMessage> history = {ask, result};
  harness->Chat(ChatRequest(history, {}));
  const auto body = harness.Body();

  const auto& items = body.at("input").as_array();
  REQUIRE(items.size() == 2);
  REQUIRE(items.at(1).at("type") == "function_call_output");
  REQUIRE(items.at(1).at("call_id") == "call_01");
  REQUIRE(items.at(1).at("output") == "int main() {}");
}

TEST_CASE("ResponsesProvider declares its tools flat, with no function wrapper", "[responses]") {
  Harness harness(RemoteConfig());
  ToolDefinition tool;
  tool.name = "read_file";
  tool.description = "Read a file";
  tool.parameters = boost::json::object{{"type", "object"}};
  std::vector<ToolDefinition> declared = {tool};
  harness->Chat(ChatRequest({}, declared));
  const auto body = harness.Body();

  const auto& tools = body.at("tools").as_array();
  REQUIRE(tools.size() == 1);
  REQUIRE(tools.front().at("type") == "function");
  REQUIRE(tools.front().at("name") == "read_file");
  REQUIRE_FALSE(tools.front().as_object().contains("function"));
}

TEST_CASE("ResponsesProvider reads the words from output_text.delta events", "[responses]") {
  Harness harness(RemoteConfig());
  Play(harness.Mock(), {
                            R"({"type":"response.created","response":{"model":"gpt-5"}})",
                            R"({"type":"response.output_text.delta","delta":"Hello "})",
                            R"({"type":"response.output_text.delta","delta":"there"})",
                            R"({"type":"response.completed","response":{"model":"gpt-5","status":"completed","usage":{"input_tokens":11,"output_tokens":2,"total_tokens":13}}})",
                        });

  const ChatResult result = harness.Send();
  REQUIRE(result.Content() == "Hello there");
  REQUIRE(result.usage.has_value());
  REQUIRE(result.usage->prompt_tokens == 11);
  REQUIRE(result.usage->completion_tokens == 2);
  REQUIRE(result.usage->total_tokens == 13);
  REQUIRE(result.model == "gpt-5");
}

TEST_CASE("ResponsesProvider takes a tool call once, from the item that completed it",
          "[responses]") {
  Harness harness(RemoteConfig());
  Play(harness.Mock(), {
                            R"({"type":"response.output_item.added","item":{"type":"function_call","id":"fc_1","call_id":"call_1","name":"read_file"}})",
                            R"({"type":"response.function_call_arguments.delta","delta":"{\"path\":"})",
                            R"({"type":"response.output_item.done","item":{"type":"function_call","id":"fc_1","call_id":"call_1","name":"read_file","arguments":"{\"path\":\"a.txt\"}"}})",
                            R"({"type":"response.completed","response":{"status":"completed"}})",
                        });

  const ChatResult result = harness.Send();
  REQUIRE(result.ToolCalls().size() == 1);
  REQUIRE(result.ToolCalls().front().name == "read_file");
  REQUIRE(result.ToolCalls().front().id == "call_1");
  REQUIRE(result.ToolCalls().front().arguments.at("path") == "a.txt");
}

TEST_CASE("ResponsesProvider flushes a tool call left open at the end", "[responses]") {
  Harness harness(RemoteConfig());
  Play(harness.Mock(), {
                            R"({"type":"response.output_item.added","item":{"type":"function_call","id":"fc_1","call_id":"call_1","name":"read_file"}})",
                        });

  const ChatResult result = harness.Send();
  REQUIRE(result.ToolCalls().size() == 1);
  CHECK(result.ToolCalls()[0].name == "read_file");
  CHECK(result.ToolCalls()[0].id == "call_1");
}

TEST_CASE("ResponsesProvider reports a failure stated as its own event", "[responses]") {
  Harness harness(RemoteConfig());
  Play(harness.Mock(), {
                            R"({"type":"response.failed","response":{"status":"failed","error":{"message":"bad model"}}})",
                        });

  REQUIRE_THROWS_AS(harness.Send(), std::system_error);
}

TEST_CASE("ResponsesProvider sends a response schema as text.format", "[responses]") {
  ResponsesProvider::Config config = RemoteConfig();
  config.response_schema = boost::json::object{
      {"type", "object"},
      {"properties", boost::json::object{{"ok", boost::json::object{{"type", "boolean"}}}}},
      {"required", boost::json::array{"ok"}},
  };
  Harness harness(config);
  harness.Send();

  const auto body = harness.Body();
  REQUIRE(body.as_object().contains("text"));
  const auto& format = body.at("text").at("format").as_object();
  REQUIRE(format.at("type") == "json_schema");
  REQUIRE(format.at("name") == "reply");
  REQUIRE(format.at("strict") == true);
  REQUIRE(format.at("schema").at("type") == "object");
}

TEST_CASE("ResponsesProvider sends temperature in the request body", "[responses]") {
  ResponsesProvider::Config config = RemoteConfig();
  config.temperature = 0.3f;
  Harness harness(config);
  harness.Send();

  const auto body = harness.Body();
  REQUIRE(body.as_object().contains("temperature"));
  REQUIRE(body.at("temperature").is_double());
  const double sent = body.at("temperature").as_double();
  REQUIRE(std::abs(sent - 0.3) < 0.01);
}

TEST_CASE("ResponsesProvider carries the server response id on emitted blocks", "[responses]") {
  Harness harness(RemoteConfig());
  Play(harness.Mock(), {
                            R"({"type":"response.output_text.delta","delta":"OK"})",
                            R"({"type":"response.completed","response":{"id":"resp_789","status":"completed"}})",
                        });

  const ChatResult result = harness.Send();
  REQUIRE(result.response_id == std::optional<std::string>("resp_789"));
  REQUIRE(result.output_blocks.size() == 1);
  REQUIRE(result.output_blocks[0].response_id == std::optional<std::string>("resp_789"));
  const boost::json::value encoded = OutputBlockToJson(result.output_blocks[0]);
  REQUIRE(encoded.at("response_id") == "resp_789");
  const OutputBlock decoded = OutputBlockFromJson(encoded);
  REQUIRE(decoded.response_id == std::optional<std::string>("resp_789"));
}

TEST_CASE("ResponsesProvider keeps reasoning summary in order", "[responses]") {
  Harness harness(RemoteConfig());
  Play(harness.Mock(), {
                            R"({"type":"response.reasoning_summary_text.delta","delta":"First thought. "})",
                            R"({"type":"response.output_text.delta","delta":"Answer."})",
                            R"({"type":"response.reasoning_summary_text.delta","delta":"Second thought."})",
                            R"({"type":"response.completed","response":{"status":"completed"}})",
                        });

  const ChatResult result = harness.Send();
  REQUIRE(result.Content() == "Answer.");
  REQUIRE(result.output_blocks.size() == 3);
  REQUIRE(result.output_blocks[0].kind == OutputBlock::Kind::kReasoning);
  REQUIRE(result.output_blocks[0].text == "First thought. ");
  REQUIRE(result.output_blocks[1].kind == OutputBlock::Kind::kText);
  REQUIRE(result.output_blocks[1].text == "Answer.");
  REQUIRE(result.output_blocks[2].kind == OutputBlock::Kind::kReasoning);
  REQUIRE(result.output_blocks[2].text == "Second thought.");
  const std::vector<const OutputBlock*> reasoning = ReasoningOutputBlocks(result.output_blocks);
  REQUIRE(reasoning.size() == 2);
  CHECK(reasoning[0]->text == "First thought. ");
  CHECK(reasoning[1]->text == "Second thought.");
}

TEST_CASE("ResponsesProvider emits NIM reasoning_text deltas in order", "[responses]") {
  Harness harness(RemoteConfig());
  Play(harness.Mock(), {
                            R"({"type":"response.created","response":{"model":"nvidia/nemotron-3.5-super-vl-120b-a12b"}})",
                            R"({"type":"response.output_item.added","item":{"type":"reasoning","id":"rs_1","summary":[],"content":[],"status":"in_progress"}})",
                            R"({"type":"response.content_part.added","part":{"type":"reasoning_text","text":""}})",
                            R"({"type":"response.reasoning_text.delta","delta":"The "})",
                            R"({"type":"response.reasoning_text.delta","delta":"user asks 2+2."})",
                            R"({"type":"response.reasoning_text.done","text":"The user asks 2+2."})",
                            R"({"type":"response.content_part.done","part":{"type":"reasoning_text","text":"The user asks 2+2."}})",
                            R"({"type":"response.output_item.done","item":{"type":"reasoning","id":"rs_1","summary":[],"content":[{"type":"reasoning_text","text":"The user asks 2+2."}],"status":"completed"}})",
                            R"({"type":"response.output_item.added","item":{"type":"message","id":"msg_1","role":"assistant","status":"in_progress"}})",
                            R"({"type":"response.content_part.added","part":{"type":"output_text","text":""}})",
                            R"({"type":"response.output_text.delta","delta":"4"})",
                            R"({"type":"response.output_text.done","text":"4"})",
                            R"({"type":"response.content_part.done","part":{"type":"output_text","text":"4"}})",
                            R"({"type":"response.output_item.done","item":{"type":"message","id":"msg_1","role":"assistant","status":"completed"}})",
                            R"({"type":"response.completed","response":{"id":"resp_nim","status":"completed","usage":{"input_tokens":20,"output_tokens":8,"total_tokens":28,"output_tokens_details":{"reasoning_tokens":7}}}})",
                        });

  const ChatResult result = harness.Send();
  REQUIRE(result.Content() == "4");
  REQUIRE(result.output_blocks.size() == 2);
  REQUIRE(result.output_blocks[0].kind == OutputBlock::Kind::kReasoning);
  REQUIRE(result.output_blocks[0].text == "The user asks 2+2.");
  REQUIRE(result.output_blocks[1].kind == OutputBlock::Kind::kText);
  REQUIRE(result.output_blocks[1].text == "4");
}

TEST_CASE("ResponsesProvider ignores an incomplete run that carries no usable text", "[responses]") {
  Harness harness(RemoteConfig());
  Play(harness.Mock(), {
                            R"({"type":"response.created","response":{"status":"in_progress"}})",
                            R"({"type":"response.incomplete","response":{"status":"incomplete","incomplete_details":{"reason":"max_output_tokens"}}})",
                        });

  const ChatResult result = harness.Send();
  REQUIRE(result.Content().empty());
  REQUIRE(result.ToolCalls().empty());
}

TEST_CASE("ResponsesProvider sends previous_response_id with only the new input", "[responses]") {
  Harness harness(RemoteConfig());

  ChatMessage rules;
  rules.id = 1;
  rules.role = "system";
  rules.SetText("These are the rules.");
  ChatMessage old_question;
  old_question.id = 2;
  old_question.role = "user";
  old_question.SetText("old question");
  ChatMessage old_answer;
  old_answer.id = 3;
  old_answer.role = "assistant";
  old_answer.output_blocks.push_back(
      OutputBlock{OutputBlock::Kind::kText, "old answer", {}, {}, {}});
  ChatMessage question;
  question.id = 4;
  question.role = "user";
  question.SetText("new question");

  std::vector<ChatMessage> history = {rules, old_question, old_answer, question};
  ChatRequest request(history, {});
  request.previous_response_id = "resp_123";
  harness->Chat(request);

  const auto body = harness.Body();
  REQUIRE(body.at("previous_response_id") == "resp_123");
  REQUIRE(body.at("instructions") == "These are the rules.");
  const auto& items = body.at("input").as_array();
  REQUIRE(items.size() == 1);
  REQUIRE(items.front().at("role") == "user");
  REQUIRE(boost::json::value_to<std::string>(items.front().at("content").at(0).at("text")) ==
          "new question");
}

TEST_CASE("ResponsesProvider reads a response id from completion", "[responses]") {
  Harness harness(RemoteConfig());
  Play(harness.Mock(), {
                            R"({"type":"response.output_text.delta","delta":"OK"})",
                            R"({"type":"response.completed","response":{"id":"resp_456","status":"completed"}})",
                        });

  const ChatResult result = harness.Send();
  REQUIRE(result.Content() == "OK");
  REQUIRE(result.response_id.has_value());
  REQUIRE(*result.response_id == "resp_456");
}

TEST_CASE("A refused continuation is asked again whole", "[responses]") {
  ResponsesProvider::Config config = RemoteConfig();
  config.route = products::MakeNimRoute();
  Harness harness(config);
  std::vector<std::string> bodies;
  harness.Mock().simulate_response =
      [&bodies](const std::string&, const std::string& body, const std::vector<std::string>&,
                std::function<size_t(char*, size_t)> cb) {
        bodies.push_back(body);
        if (body.find("previous_response_id") != std::string::npos) {
          throw pu::http::StatusError{http::errc::not_implemented, 501,
                                      "Validation: `previous_response_id` is not supported.",
                                      "https://integrate.api.nvidia.com/v1/responses",
                                      R"({"error":{"message":"Validation: `previous_response_id` is not supported."}})"};
        }
        const std::string chunk =
            "data: " + std::string(
                           R"({"type":"response.completed","response":{"id":"resp_whole","status":"completed"}})") +
            "\n\n";
        cb(const_cast<char*>(chunk.data()), chunk.size());
      };

  ChatMessage hello;
  hello.id = 1;
  hello.timestamp = "now";
  hello.role = "user";
  hello.SetText("Hello");
  std::vector<ChatMessage> history = {hello};
  ChatRequest request(history, {});
  request.previous_response_id = "resp_gone";
  const ChatResult result = harness->Chat(request);

  REQUIRE(bodies.size() == 2);
  REQUIRE(bodies[0].find("previous_response_id") != std::string::npos);
  REQUIRE(bodies[1].find("previous_response_id") == std::string::npos);
  REQUIRE(bodies[1].find("Hello") != std::string::npos);
  REQUIRE_FALSE(result.response_id.has_value());
}

TEST_CASE("A 404 on the responses route crosses as the peer raised it", "[responses]") {
  Harness harness(RemoteConfig());
  harness.Mock().simulate_response = [](const std::string&, const std::string&,
                                        const std::vector<std::string>&, std::function<size_t(char*, size_t)>) {
    throw pu::http::StatusError{http::errc::not_found, 404, "page not found"};
  };

  ChatMessage hello;
  hello.id = 1;
  hello.timestamp = "now";
  hello.role = "user";
  hello.SetText("Hello");
  std::vector<ChatMessage> history = {hello};
  try {
    (void)harness->Chat(ChatRequest(history, {}));
    FAIL("a 404 was accepted");
  } catch (const pu::http::StatusError& e) {
    REQUIRE(e.status() == 404);
    REQUIRE(std::string(e.what()) == "HTTP error 404: page not found: Not Found");
  }
}

TEST_CASE("A product that refuses continuations stops being offered one", "[responses]") {
  ResponsesProvider::Config config = RemoteConfig();
  config.route = products::MakeNimRoute();
  Harness harness(config);
  std::vector<std::string> bodies;
  harness.Mock().simulate_response =
      [&bodies](const std::string&, const std::string& body, const std::vector<std::string>&,
                std::function<size_t(char*, size_t)> cb) {
        bodies.push_back(body);
        if (body.find("previous_response_id") != std::string::npos) {
          throw pu::http::StatusError{http::errc::not_implemented, 501,
                                      "Validation: `previous_response_id` is not supported.",
                                      "https://integrate.api.nvidia.com/v1/responses",
                                      R"({"error":{"message":"Validation: `previous_response_id` is not supported."}})"};
        }
        const std::string chunk =
            "data: " + std::string(
                           R"({"type":"response.completed","response":{"id":"resp_whole","status":"completed"}})") +
            "\n\n";
        cb(const_cast<char*>(chunk.data()), chunk.size());
      };

  ChatMessage hello;
  hello.id = 1;
  hello.timestamp = "now";
  hello.role = "user";
  hello.SetText("Hello");
  std::vector<ChatMessage> history = {hello};
  ChatRequest request(history, {});
  request.previous_response_id = "resp_gone";
  const ChatResult result = harness->Chat(request);

  REQUIRE(bodies.size() == 2);
  REQUIRE_FALSE(result.response_id.has_value());
}
TEST_CASE("ResponsesProvider refuses a file attachment instead of dropping it", "[responses]") {
  Harness harness(RemoteConfig());
  ChatMessage message;
  message.id = 1;
  message.role = "user";
  message.content = {ContentBlock{BlockKind::kFile, {}, "xyz", "text/plain", "note.txt", {}}};
  const std::vector<ChatMessage> history{message};
  REQUIRE_THROWS_AS(harness->Chat(ChatRequest(history, {})), std::system_error);
}

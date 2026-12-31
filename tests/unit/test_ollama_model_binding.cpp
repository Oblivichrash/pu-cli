// SPDX-License-Identifier: GPL-3.0-only

#include <functional>
#include "llm/protocols/ollama_native/provider.hpp"
#include "pu/llm/projection.hpp"
#include "pu/products/model_binding.hpp"
#include "tests/mocks/provider_harness.hpp"
#include <catch2/catch_test_macros.hpp>
#include <boost/json.hpp>

using namespace pu;
using namespace pu::tests;

namespace {

using Harness = ProviderHarness<OllamaNativeProvider, OllamaNativeProvider::Config>;

OllamaNativeProvider::Config LocalConfig(const char* model = "llama3.2:1b",
                                   const char* address = "http://localhost:11434") {
  OllamaNativeProvider::Config config;
  config.model = model;
  config.address = address;
  return config;
}

void SetNativeEffort(OllamaNativeProvider::Config& config, const std::string& native) {
  if (native == "auto") return;
  config.reasoning.kind = products::NativeReasoning::Kind::kEffort;
  config.reasoning.effort = native == "none" ? products::ReasoningEffort::kOff
                                               : *products::ParseReasoningEffort(native);
  config.reasoning.native_word = native;
}

}  // namespace

TEST_CASE("OllamaNativeProvider request building", "[ollama]") {
  auto config = LocalConfig();
  config.temperature = 0.5f;

  Harness harness(std::move(config));
  const auto body = harness.ProbeBody("Hello");

  REQUIRE(body.at("model") == "llama3.2:1b");
  REQUIRE(body.at("stream") == true);
  REQUIRE(body.at("options").at("temperature") == 0.5f);
  REQUIRE_FALSE(body.as_object().contains("max_tokens"));
  REQUIRE_FALSE(body.at("options").as_object().contains("num_predict"));
}

TEST_CASE("A model binding leaves the token cap unset until it is asked for", "[config]") {
  const auto config_from = [](const char* text) {
    return boost::json::value_to<pu::products::ModelBinding>(boost::json::parse(text));
  };

  REQUIRE_FALSE(config_from(R"({"product": "ollama", "protocol": "ollama-native","model":"m","context_window":8192})").max_tokens.has_value());
  REQUIRE(config_from(R"({"product": "ollama", "protocol": "ollama-native","model":"m","context_window":8192,"max_tokens":4096})").max_tokens == 4096);

  const auto bare = config_from(R"({"product": "ollama", "protocol": "ollama-native","model":"m","context_window":8192})");
  const auto written = boost::json::value_from(bare).as_object();
  REQUIRE_FALSE(written.contains("max_tokens"));
}

TEST_CASE("OllamaNativeProvider sends a thinking level as top-level think", "[ollama]") {
  const auto body_for = [](const std::string& level) {
    auto config = LocalConfig();
    SetNativeEffort(config, level);
    Harness harness(std::move(config));
    return harness.ProbeBody("Hello");
  };

  REQUIRE(body_for("none").at("think") == false);
  REQUIRE(body_for("low").at("think") == "low");
  REQUIRE(body_for("high").at("think") == "high");
  REQUIRE(body_for("minimal").at("think") == "minimal");
  REQUIRE(body_for("xhigh").at("think") == "xhigh");
  REQUIRE(body_for("max").at("think") == "max");
  REQUIRE(body_for("ultra").at("think") == "ultra");

  const auto undecided = body_for("auto");
  REQUIRE_FALSE(undecided.as_object().contains("think"));
}

TEST_CASE("OllamaNativeProvider full streaming callback", "[ollama][streaming]") {
  Harness harness(LocalConfig());

  std::vector<std::string> chunks = {R"({"message":{"content":"Hello"}})",
                                     R"({"message":{"content":" world"}})", R"({"done":true})"};

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&,
                                         std::function<size_t(char*, size_t)> cb) {
    for (const auto& chunk : chunks) {
      std::string data = chunk + "\n";
      cb(data.data(), data.size());
    }
  };

  std::string accumulated;
  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  const std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}, [&](const OutputEvent& event) {
    accumulated += event.text;
  }));

  REQUIRE(result.Content() == "Hello world");
  REQUIRE_FALSE(result.usage.has_value());
}

TEST_CASE("OllamaNativeProvider joins consecutive thinking deltas into one block", "[ollama][reasoning]") {
  Harness harness(LocalConfig());

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&,
                                         std::function<size_t(char*, size_t)> cb) {
    for (const char* chunk : {R"({"message":{"thinking":"Let me "}})" "\n",
                              R"({"message":{"thinking":"think."}})" "\n",
                              R"({"message":{"content":"done"},"done":true})" "\n"}) {
      std::string line = chunk;
      cb(line.data(), line.size());
    }
  };

  auto result = harness.Send();

  const std::vector<const OutputBlock*> reasoning = ReasoningOutputBlocks(result.output_blocks);
  REQUIRE(reasoning.size() == 1);
  REQUIRE(reasoning.front()->text == "Let me think.");
  REQUIRE(result.Content() == "done");
}

TEST_CASE("OllamaNativeProvider reports the token counts it was sent", "[ollama][usage]") {
  Harness harness(LocalConfig());

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&,
                                         std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"({"message":{"content":"hi"}})"
        "\n"
        R"({"message":{"content":""},"done":true,"prompt_eval_count":21,"eval_count":9,"total_duration":123456,"eval_duration":789})"
        "\n";
    cb(chunk.data(), chunk.size());
  };

  auto result = harness.Send();

  REQUIRE(result.usage.has_value());
  REQUIRE(result.usage->prompt_tokens == 21);
  REQUIRE(result.usage->completion_tokens == 9);
}

TEST_CASE("OllamaNativeProvider reads a captured thinking stream", "[ollama]") {
  Harness harness(LocalConfig("gpt-oss:120b", "https://ollama.com"));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&,
                                         std::function<size_t(char*, size_t)> cb) {
    const std::string chunk = ReadFixture("ollama-thinking.ndjson");
    cb(const_cast<char*>(chunk.data()), chunk.size());
  };

  auto result = harness.Send();

  REQUIRE(result.Content() == "pong");
  REQUIRE(result.finish_reason == "stop");
  REQUIRE(result.model == "gpt-oss:120b");
  REQUIRE(result.usage.has_value());
  REQUIRE(result.usage->prompt_tokens == 73);
  REQUIRE(result.usage->completion_tokens == 42);
  REQUIRE(result.usage->cached_tokens == 48);
}

TEST_CASE("OllamaNativeProvider ignores a blank line in the stream", "[ollama][streaming]") {
  Harness harness(LocalConfig());

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&,
                                         std::function<size_t(char*, size_t)> cb) {
    std::string chunk = R"({"message":{"content":"hi"}})"
                        "\n"
                        "\n"
                        R"({"message":{"content":""},"done":true})"
                        "\n";
    cb(chunk.data(), chunk.size());
  };

  auto result = harness.Send();

  REQUIRE(result.Content() == "hi");
}

TEST_CASE("OllamaNativeProvider tool calling stream", "[ollama][tools]") {
  Harness harness(LocalConfig());

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&,
                                         std::function<size_t(char*, size_t)> cb) {
    std::string data =
        R"({"message":{"content":"Running ls","tool_calls":[{"function":{"name":"execute_bash","arguments":{"command":"ls"}}}]}})" +
        std::string("\n");
    std::string done = R"({"done":true})" + std::string("\n");
    cb(data.data(), data.size());
    cb(done.data(), done.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("list files");
  std::vector<ChatMessage> history = {message};
  ToolDefinition tool;
  tool.name = "execute_bash";
  tool.parameters = boost::json::object{};
  std::vector<ToolDefinition> tools = {tool};

  auto result = harness->Chat(ChatRequest(history, tools, [](const OutputEvent&) {}));

  REQUIRE(result.ToolCalls().size() == 1);
  REQUIRE(result.ToolCalls()[0].name == "execute_bash");
}

TEST_CASE("OllamaNativeProvider passes tool_call_id for tool messages", "[ollama][tools]") {
  Harness harness(LocalConfig());

  ChatMessage tool_msg;
  tool_msg.id = 1;
  tool_msg.role = "tool";
  tool_msg.SetText("result");
  tool_msg.tool_name = "execute_bash";
  tool_msg.tool_call_id = "call_42";
  std::vector<ChatMessage> history = {tool_msg};

  harness->Chat(ChatRequest(history, {}));
  auto body = harness.Body();
  REQUIRE(body.at("messages").at(0).at("role") == "tool");
  REQUIRE(body.at("messages").at(0).at("tool_name") == "execute_bash");
  REQUIRE(body.at("messages").at(0).at("tool_call_id") == "call_42");
}

TEST_CASE("OllamaNativeProvider keeps tool call names and arguments", "[ollama][tools]") {
  Harness harness(LocalConfig());

  ChatMessage assistant;
  assistant.role = "assistant";
  ToolCall call;
  call.id = "call_1";
  call.name = "ls";
  call.arguments = boost::json::parse(R"({"path":"."})");
  assistant.output_blocks.push_back(
      OutputBlock{OutputBlock::Kind::kTool, {}, {}, call, OutputToolStatus::kPending});
  std::vector<ChatMessage> history = {assistant};

  ToolDefinition tool;
  tool.name = "ls";
  tool.parameters = boost::json::object{};
  const std::vector<ToolDefinition> tools = {tool};
  harness->Chat(ChatRequest(history, tools));

  auto body = harness.Body();
  auto& sent = body.at("messages").at(0).at("tool_calls").as_array()[0];
  REQUIRE(sent.at("id") == "call_1");
  REQUIRE(sent.at("function").at("name") == "ls");
  REQUIRE(sent.at("function").at("arguments").at("path") == ".");
}

TEST_CASE("OllamaNativeProvider decodes arguments sent as a JSON string", "[ollama][tools]") {
  Harness harness(LocalConfig());

  ChatMessage assistant;
  assistant.role = "assistant";
  ToolCall call;
  call.id = "call_1";
  call.name = "ls";
  call.arguments = boost::json::value(R"({"path":"."})");
  assistant.output_blocks.push_back(
      OutputBlock{OutputBlock::Kind::kTool, {}, {}, call, OutputToolStatus::kPending});
  std::vector<ChatMessage> history = {assistant};

  ToolDefinition tool;
  tool.name = "ls";
  tool.parameters = boost::json::object{};
  const std::vector<ToolDefinition> tools = {tool};
  harness->Chat(ChatRequest(history, tools));

  auto body = harness.Body();
  auto& sent = body.at("messages").at(0).at("tool_calls").as_array()[0];
  REQUIRE(sent.at("function").at("arguments").is_object());
  REQUIRE(sent.at("function").at("arguments").at("path") == ".");
}

TEST_CASE("OllamaNativeProvider reports why the reply stopped", "[ollama][streaming]") {
  Harness harness(LocalConfig());

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&,
                                         std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"({"message":{"content":"half"},"done":true,"done_reason":"length"})" + std::string("\n");
    cb(chunk.data(), chunk.size());
  };

  auto result = harness.Send("write a lot");

  REQUIRE(result.Content() == "half");
  REQUIRE(result.finish_reason == "length");
}

TEST_CASE("OllamaNativeProvider keeps the reasoning a thinking model reports", "[ollama][streaming]") {
  Harness harness(LocalConfig("deepseek-r1:7b"));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&,
                                         std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"({"message":{"content":"","thinking":"weighing the options"},"done":true})" +
        std::string("\n");
    cb(chunk.data(), chunk.size());
  };

  auto result = harness.Send("think about it");

  REQUIRE(llm::ProjectReasoningText(ReasoningOutputBlocks(result.output_blocks)) ==
          "weighing the options");
  REQUIRE(result.Content().empty());
}

TEST_CASE("Reasoning fragments coalesce into one block, a signed one starts a new block",
          "[ollama][streaming]") {
  Harness harness(LocalConfig("deepseek-r1:7b"));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&,
                                         std::function<size_t(char*, size_t)> cb) {
    for (const char* fragment : {R"({"message":{"thinking":"weigh"}})",
                                 R"({"message":{"thinking":"ing"}})"}) {
      std::string chunk = std::string(fragment) + "\n";
      cb(chunk.data(), chunk.size());
    }
    std::string last = R"({"message":{"thinking":"done"},"done":true})" + std::string("\n");
    cb(last.data(), last.size());
  };

  auto result = harness.Send("think");

  const std::vector<const OutputBlock*> reasoning = ReasoningOutputBlocks(result.output_blocks);
  REQUIRE(reasoning.size() == 1);
  REQUIRE(reasoning[0]->text == "weighingdone");
}

TEST_CASE("OllamaNativeProvider raises an error sent inside the stream", "[ollama][error]") {
  Harness harness(LocalConfig("missing-model"));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&,
                                         std::function<size_t(char*, size_t)> cb) {
    std::string chunk = R"({"error":"model not found"})" + std::string("\n");
    cb(chunk.data(), chunk.size());
  };

  try {
    harness.Send();
    FAIL("an error inside the stream should reach the caller");
  } catch (const std::exception& e) {
    REQUIRE(std::string(e.what()).find("model not found") != std::string::npos);
  }
}

TEST_CASE("OllamaNativeProvider reports the model that answered", "[ollama][streaming]") {
  Harness harness(LocalConfig("llama3.2"));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&,
                                         std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        std::string(R"({"model":"llama3.2:1b","message":{"content":"hi"},"done":false})") + "\n" +
        std::string(
            R"({"model":"llama3.2:1b","message":{"content":""},"done":true,"done_reason":"stop"})") +
        "\n";
    cb(chunk.data(), chunk.size());
  };

  auto result = harness.Send();

  REQUIRE(result.model == "llama3.2:1b");
}

TEST_CASE("OllamaNativeProvider hands reasoning to the caller as it arrives", "[ollama][streaming]") {
  Harness harness(LocalConfig("deepseek-r1:7b"));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&,
                                         std::function<size_t(char*, size_t)> cb) {
    std::string chunk = R"({"message":{"content":"","thinking":"weighing "}})"
                        "\n"
                        R"({"message":{"content":"","thinking":"the options"}})"
                        "\n"
                        R"({"message":{"content":"answer"},"done":true,"done_reason":"stop"})"
                        "\n";
    cb(chunk.data(), chunk.size());
  };

  std::string streamed;
  std::string content;
  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("think");
  const std::vector<ChatMessage> history = {message};
  ChatRequest request(history, {});
  request.on_output = [&](const pu::OutputEvent& event) {
    if (event.kind == pu::OutputEvent::Kind::kReasoning) {
      streamed += event.text;
    } else if (event.kind == pu::OutputEvent::Kind::kText) {
      content += event.text;
    }
  };
  auto result = harness->Chat(request);

  REQUIRE(streamed == "weighing the options");
  REQUIRE(content == "answer");
  REQUIRE(llm::ProjectReasoningText(ReasoningOutputBlocks(result.output_blocks)) ==
          "weighing the options");
}

TEST_CASE("OllamaNativeProvider replays thinking only where a tool-carrying request needs it",
          "[ollama][reasoning]") {
  const auto messages_for = [](bool with_tools) {
    OllamaNativeProvider::Config config = LocalConfig("deepseek-r1:7b");
    config.reasoning_echo = products::kEchoToolCalls;

    ChatMessage assistant;
    assistant.id = 2;
    assistant.timestamp = "now";
    assistant.role = kAssistantRole;
    assistant.output_blocks.push_back(
        OutputBlock{OutputBlock::Kind::kText, "done", {}, {}, {}});
    assistant.output_blocks.push_back(
        OutputBlock{OutputBlock::Kind::kReasoning, "weighing", {}, {}, {}});

    ChatMessage user;
    user.id = 1;
    user.timestamp = "now";
    user.role = kUserRole;
    user.SetText("run it");

    ToolDefinition tool;
    tool.name = "exec";
    tool.parameters = boost::json::object{};

    Harness harness(std::move(config));
    harness->Chat(ChatRequest(std::vector<ChatMessage>{user, assistant},
                              with_tools ? std::vector<ToolDefinition>{tool}
                                         : std::vector<ToolDefinition>{}));
    return harness.Body().at("messages").as_array();
  };

  REQUIRE_FALSE(json::HasKey(messages_for(false).at(1), "thinking"));
  REQUIRE(boost::json::value_to<std::string>(messages_for(true).at(1).at("thinking")) == "weighing");
}

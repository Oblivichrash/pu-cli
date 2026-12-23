// SPDX-License-Identifier: GPL-3.0-only

#include <functional>
#include "llm/protocols/chat_completions/provider.hpp"
#include "pu/llm/projection.hpp"
#include "tests/mocks/provider_harness.hpp"

#include "pu/llm/error.hpp"
#include "pu/core/status_error.hpp"
#include <system_error>

#include <catch2/catch_test_macros.hpp>
#include <boost/json.hpp>
#include "pu/core/json.hpp"

#include <chrono>

using namespace pu;
using namespace pu::tests;

namespace {

using Harness = ProviderHarness<ChatCompletionsProvider, ChatCompletionsProvider::Config>;

core::RetryPolicy ImmediatePolicy(int attempts = 3) {
  core::RetryPolicy policy;
  policy.max_attempts = attempts;
  policy.initial_delay = std::chrono::milliseconds{0};
  policy.max_delay = std::chrono::milliseconds{0};
  return policy;
}

ChatCompletionsProvider::Config RemoteConfig(const char* model = "gpt-4o-mini",
                                    const char* address = "https://api.openai.com/v1") {
  ChatCompletionsProvider::Config config;
  config.model = model;
  config.address = address;
  config.api_key = "test-key";
  config.protocol = products::Protocol::kChatCompletions;
  config.address = address;
  return config;
}

void SetNativeEffort(ChatCompletionsProvider::Config& config, const std::string& native) {
  config.reasoning.kind = products::NativeReasoning::Kind::kEffort;
  config.reasoning.effort = native == "none" ? products::ReasoningEffort::kOff
                                               : *products::ParseReasoningEffort(native);
  config.reasoning.native_word = native;
}

}  // namespace

TEST_CASE("ChatCompletionsProvider uses the protocol endpoint path", "[openai]") {
  auto config = RemoteConfig();

  Harness harness(std::move(config));
  harness.Send();

  REQUIRE(harness.Mock().last_url == "https://api.openai.com/v1/chat/completions");
}

TEST_CASE("ChatCompletionsProvider request building", "[openai]") {
  auto config = RemoteConfig();
  config.temperature = 0.7f;

  Harness harness(std::move(config));
  const auto body = harness.ProbeBody("Hello");

  REQUIRE(body.at("model") == "gpt-4o-mini");
  REQUIRE(body.at("stream") == true);
  REQUIRE(body.at("temperature") == 0.7f);
  REQUIRE_FALSE(body.as_object().contains("max_tokens"));

  bool has_auth = false;
  for (const auto& h : harness.Mock().last_headers) {
    if (h.find("Authorization: Bearer test-key") != std::string::npos) has_auth = true;
  }
  REQUIRE(has_auth);
}

TEST_CASE("ChatCompletionsProvider sends the token cap only when one is configured", "[openai]") {
  const auto body_for = [](std::optional<int> cap) {
    auto config = RemoteConfig();
    config.max_tokens = cap;
    Harness harness(std::move(config));
    return harness.ProbeBody("Hello");
  };

  REQUIRE_FALSE(body_for(std::nullopt).as_object().contains("max_tokens"));
  REQUIRE(body_for(4096).at("max_tokens") == 4096);
}

TEST_CASE("ChatCompletionsProvider does not send Authorization header when api_key is empty", "[openai]") {
  auto config = RemoteConfig("local-model", "http://localhost:8080/v1");
  config.api_key = "";

  Harness harness(std::move(config));
  harness->Chat(ChatRequest(harness.History("Hi"), {}));

  bool has_auth = false;
  for (const auto& h : harness.Mock().last_headers) {
    if (h.find("Authorization:") != std::string::npos) has_auth = true;
  }
  REQUIRE_FALSE(has_auth);
}

TEST_CASE("ChatCompletionsProvider sends the extra headers a product asks for", "[openai]") {
  auto config = RemoteConfig("local-model", "http://localhost:8080/v1");
  config.request_style.static_headers.push_back("X-Domain: example.invalid");

  Harness harness(std::move(config));
  harness->Chat(ChatRequest(harness.History("Hi"), {}));

  bool has_domain = false;
  for (const auto& h : harness.Mock().last_headers) {
    if (h == "X-Domain: example.invalid") has_domain = true;
  }
  REQUIRE(has_domain);
}

TEST_CASE("ChatCompletionsProvider full streaming callback", "[openai][streaming]") {
  auto config = RemoteConfig("gpt-4o-mini");
  config.api_key = "test-key";

  Harness harness(std::move(config));

  std::vector<std::string> chunks = {R"(data: {"choices":[{"delta":{"content":"Hello"}}]})",
                                     R"(data: {"choices":[{"delta":{"content":" world"}}]})",
                                     R"(data: [DONE])"};

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    for (const auto& chunk : chunks) {
      std::string data = chunk + "\n";
      cb(data.data(), data.size());
    }
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  const std::vector<ChatMessage> history = {message};

  std::string accumulated;
  auto result = harness->Chat(ChatRequest(history, {}, [&](const OutputEvent& event) { accumulated += event.text; }));

  REQUIRE(result.Content() == "Hello world");
  REQUIRE_FALSE(result.usage.has_value());
}

TEST_CASE("ChatCompletionsProvider asks for token usage and reports it", "[openai][usage]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk = R"(data: {"choices":[{"delta":{"content":"hi"}}]})"
                        "\n"
                        R"(data: {"choices":[],"usage":{"prompt_tokens":11,"completion_tokens":7}})"
                        "\n"
                        "data: [DONE]\n";
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  auto body = harness.Body();
  REQUIRE(body.at("stream_options").at("include_usage") == true);

  REQUIRE(result.usage.has_value());
  REQUIRE(result.usage->prompt_tokens == 11);
  REQUIRE(result.usage->completion_tokens == 7);
}

TEST_CASE("ChatCompletionsProvider reads the counts it models from a real product response",
          "[openai][usage][fixture]") {
  auto config = RemoteConfig("deepseek-v4-flash");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    const std::string chunk = ReadFixture("workbuddy-usage.sse");
    cb(const_cast<char*>(chunk.data()), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.Content() == "pong");
  REQUIRE(result.finish_reason == "stop");
  REQUIRE(result.model == "deepseek-v4-flash");
  REQUIRE(result.usage.has_value());
  REQUIRE(result.usage->prompt_tokens == 549556);
  REQUIRE(result.usage->completion_tokens == 2);
  REQUIRE(result.usage->total_tokens == 549558);
  REQUIRE(result.usage->cached_tokens == 549376);
}

TEST_CASE("ChatCompletionsProvider handles HTTP errors", "[openai][error]") {
  auto config = RemoteConfig("gpt-4o-mini");
  config.api_key = "invalid-key";

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)>) {
    throw std::system_error{pu::llm::errc::provider_refused, "HTTP error 401: Unauthorized"};
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  REQUIRE_THROWS_AS(harness->Chat(ChatRequest(history, {})), std::system_error);
}

TEST_CASE("ChatCompletionsProvider tool calling stream", "[openai][tools]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk1 =
        R"(data: {"choices":[{"delta":{"tool_calls":[{"index":0,"id":"call_1","function":{"name":"exec","arguments":"ls"}}]}}]})" +
        std::string("\n");
    std::string chunk2 = "data: [DONE]\n";
    cb(chunk1.data(), chunk1.size());
    cb(chunk2.data(), chunk2.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("list");
  std::vector<ChatMessage> history = {message};
  ToolDefinition tool;
  tool.name = "exec";
  tool.parameters = boost::json::object{};
  std::vector<ToolDefinition> tools = {tool};

  auto result = harness->Chat(ChatRequest(history, tools, [](const OutputEvent&) {}));

  REQUIRE(result.ToolCalls().size() == 1);
  REQUIRE(result.ToolCalls()[0].id == "call_1");
  REQUIRE(result.ToolCalls()[0].name == "exec");
}

TEST_CASE("ChatCompletionsProvider turns thinking off with the level the api names", "[openai]") {
  // DeepSeek reads a top-level none and stops reasoning; the request carries no
  // extra_body marker that would leave reasoning on.
  auto config = RemoteConfig("deepseek-reasoner", "https://api.deepseek.com/v1");
  config.api_key = "test-key";
  SetNativeEffort(config, "none");

  Harness harness(std::move(config));

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  harness->Chat(ChatRequest(history, {}));

  auto body = harness.Body();
  REQUIRE(body.at("reasoning_effort") == "none");
  REQUIRE_FALSE(json::HasKey(body, "extra_body"));
}

TEST_CASE("ChatCompletionsProvider sends nothing about thinking for the absent level", "[openai]") {
  auto config = RemoteConfig("deepseek-reasoner", "https://api.deepseek.com/v1");
  config.api_key = "test-key";

  Harness harness(std::move(config));

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  harness->Chat(ChatRequest(history, {}));

  auto body = harness.Body();
  REQUIRE_FALSE(json::HasKey(body, "extra_body"));
  REQUIRE_FALSE(json::HasKey(body, "reasoning_effort"));
}

TEST_CASE("ChatCompletionsProvider sends a named level as reasoning_effort", "[openai]") {
  for (const std::string& level : {std::string("low"), std::string("medium"), std::string("high")}) {
    auto config = RemoteConfig("o4-mini");
    config.api_key = "test-key";
    SetNativeEffort(config, level);

    Harness harness(std::move(config));

    ChatMessage message;
    message.id = 1;
    message.timestamp = "now";
    message.role = "user";
    message.SetText("think hard");
    const std::vector<ChatMessage> history = {message};
    harness->Chat(ChatRequest(history, {}));

    auto body = harness.Body();
    REQUIRE(boost::json::value_to<std::string>(body.at("reasoning_effort")) == level);
    REQUIRE_FALSE(json::HasKey(body, "extra_body"));
  }
}

TEST_CASE("ChatCompletionsProvider sends each level as itself, not as a neighbour", "[openai]") {
  const auto effort_for = [](const std::string& level) {
    auto config = RemoteConfig("o4-mini");
    config.api_key = "test-key";
    SetNativeEffort(config, level);

    Harness harness(std::move(config));

    ChatMessage message;
    message.id = 1;
    message.timestamp = "now";
    message.role = "user";
    message.SetText("think hard");
    const std::vector<ChatMessage> history = {message};
    harness->Chat(ChatRequest(history, {}));

    return json::ValueOrDefault<std::string>(harness.Body(), "reasoning_effort", "");
  };

  CHECK(effort_for("none") == "none");
  CHECK(effort_for("minimal") == "minimal");
  CHECK(effort_for("low") == "low");
  CHECK(effort_for("medium") == "medium");
  CHECK(effort_for("high") == "high");
  CHECK(effort_for("xhigh") == "xhigh");
  CHECK(effort_for("max") == "max");
  CHECK(effort_for("ultra") == "ultra");
}

TEST_CASE("ChatCompletionsProvider reports why the reply stopped", "[openai][streaming]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk = R"(data: {"choices":[{"delta":{"content":"half"},"finish_reason":null}]})"
                        "\n"
                        R"(data: {"choices":[{"delta":{},"finish_reason":"length"}]})"
                        "\n"
                        "data: [DONE]\n";
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("write a lot");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.Content() == "half");
  REQUIRE(result.finish_reason == "length");
}

TEST_CASE("ChatCompletionsProvider raises an error sent inside the stream", "[openai][error]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"(data: {"error":{"message":"rate limit reached","type":"rate_limit_error"}})"
        "\n";
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  try {
    harness->Chat(ChatRequest(history, {}));
    FAIL("an error inside the stream should reach the caller");
  } catch (const std::exception& e) {
    REQUIRE(std::string(e.what()).find("rate limit reached") != std::string::npos);
  }
}

TEST_CASE("ChatCompletionsProvider keeps a refusal as the reply", "[openai][streaming]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk = R"(data: {"choices":[{"delta":{"refusal":"I cannot help with that"}}]})"
                        "\n"
                        "data: [DONE]\n";
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.Content() == "I cannot help with that");
}

TEST_CASE("ChatCompletionsProvider keeps a refusal that arrives beside content", "[openai][streaming]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"(data: {"choices":[{"delta":{"content":"Here is the answer"}}]})"
        "\n"
        R"(data: {"choices":[{"delta":{"refusal":"I cannot help with that"}}]})"
        "\n"
        "data: [DONE]\n";
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.Content() == "Here is the answer\nI cannot help with that");
}

TEST_CASE("ChatCompletionsProvider keeps tool calls from a stream that ends without its sentinel",
          "[openai][tools]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"(data: {"choices":[{"delta":{"tool_calls":[{"index":0,"id":"call_1","function":{"name":"exec","arguments":"{}"}}]}}]})" +
        std::string("\n");
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("list");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.ToolCalls().size() == 1);
  REQUIRE(result.ToolCalls()[0].name == "exec");
}

TEST_CASE("ChatCompletionsProvider rejects a tool call the token cap cut short", "[openai][tools]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"(data: {"choices":[{"delta":{"tool_calls":[{"index":0,"id":"call_1","function":{"name":"write_file","arguments":"{\"path\": \"/tmp/a\","}}]},"finish_reason":"length"}]})" +
        std::string("\n");
    std::string done = "data: [DONE]\n";
    cb(chunk.data(), chunk.size());
    cb(done.data(), done.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("write");
  std::vector<ChatMessage> history = {message};
  REQUIRE_THROWS_AS(harness->Chat(ChatRequest(history, {})), std::system_error);
}

TEST_CASE("ChatCompletionsProvider keeps a tool call whose arguments are not JSON", "[openai][tools]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"(data: {"choices":[{"delta":{"tool_calls":[{"index":0,"id":"call_1","function":{"name":"exec","arguments":"ls -la"}}]}}]})" +
        std::string("\n");
    std::string done = "data: [DONE]\n";
    cb(chunk.data(), chunk.size());
    cb(done.data(), done.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("run");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.ToolCalls().size() == 1);
  REQUIRE(result.ToolCalls()[0].name == "exec");
}

TEST_CASE("ChatCompletionsProvider keeps a tool call that arrives without an index", "[openai][tools]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"(data: {"choices":[{"delta":{"tool_calls":[{"id":"call_7","function":{"name":"exec","arguments":"{}"}}]}}]})"
        "\n"
        "data: [DONE]\n";
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("list");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.ToolCalls().size() == 1);
  REQUIRE(result.ToolCalls()[0].id == "call_7");
  REQUIRE(result.ToolCalls()[0].arguments.is_object());
}


TEST_CASE("ChatCompletionsProvider merges parallel tool calls by index", "[openai][tools]") {
  auto config = RemoteConfig("gpt-4o-mini");
  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"(data: {"choices":[{"delta":{"tool_calls":[{"index":0,"id":"call_b","function":{"name":"two","arguments":"{\"y\":"}},{"index":1,"id":"call_a","function":{"name":"one","arguments":"{\"x\":"}}]}}]})" +
        std::string("\n") +
        R"(data: {"choices":[{"delta":{"tool_calls":[{"index":1,"function":{"arguments":"1}"}},{"index":0,"function":{"arguments":"2}"}}]}}]})" +
        std::string("\n") +
        "data: [DONE]\n";
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("list");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.ToolCalls().size() == 2);
  REQUIRE(result.ToolCalls()[0].id == "call_b");
  REQUIRE(result.ToolCalls()[0].arguments.at("y") == 2);
  REQUIRE(result.ToolCalls()[1].id == "call_a");
  REQUIRE(result.ToolCalls()[1].arguments.at("x") == 1);
}

TEST_CASE("ChatCompletionsProvider ignores frames after the stream sentinel", "[openai][tools]") {
  auto config = RemoteConfig("gpt-4o-mini");
  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"(data: {"choices":[{"delta":{"content":"before"}}]})" + std::string("\n") +
        "data: [DONE]\n" +
        R"(data: {"choices":[{"delta":{"content":"after"}}]})" + std::string("\n");
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));
  REQUIRE(result.Content() == "before");
}

TEST_CASE("ChatCompletionsProvider drops a truncated tool call when the stream has no sentinel",
          "[openai][tools]") {
  auto config = RemoteConfig("gpt-4o-mini");
  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"(data: {"choices":[{"delta":{"tool_calls":[{"index":0,"id":"call_1","function":{"name":"write_file","arguments":"{\"path\":"}}]}}]})" +
        std::string("\n");
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("write");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));
  REQUIRE(result.ToolCalls().empty());
}

TEST_CASE("ChatCompletionsProvider refuses a capacity-full business code without retry",
          "[openai][upstream]") {
  auto config = RemoteConfig("gpt-4o-mini");
  Harness harness(std::move(config));
  int responses = 0;

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)>) {
    ++responses;
    throw pu::http::StatusError{pu::llm::make_error_code(pu::llm::errc::provider_refused), 200,
                                "capacity full", "", R"({"code":6021,"message":"full"})", "",
                                "6021"};
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  REQUIRE_THROWS_AS(harness->Chat(ChatRequest(history, {})), std::system_error);
  REQUIRE(responses == 1);
}

TEST_CASE("ChatCompletionsProvider reads a frame that carries message instead of delta",
          "[openai][streaming]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"(data: {"choices":[{"message":{"content":"the whole answer"},"finish_reason":"stop"}]})" +
        std::string("\n");
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.Content() == "the whole answer");
  REQUIRE(result.finish_reason == "stop");
}

TEST_CASE("ChatCompletionsProvider reports the model that answered", "[openai][streaming]") {
  auto config = RemoteConfig("gpt-4o-mini");
  config.model = "gpt-4o-mini";  // what was asked for

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"(data: {"model":"gpt-4o-mini-2024-07-18","choices":[{"delta":{"content":"hi"},"finish_reason":null}]})"
        "\n"
        R"(data: {"model":"gpt-4o-mini-2024-07-18","choices":[{"delta":{},"finish_reason":"stop"}]})"
        "\n"
        "data: [DONE]\n";
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.model == "gpt-4o-mini-2024-07-18");
}

TEST_CASE("ChatCompletionsProvider hands reasoning to the caller as it arrives", "[openai][streaming]") {
  auto config = RemoteConfig("deepseek-reasoner");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"(data: {"choices":[{"delta":{"reasoning_content":"weighing "}}]})"
        "\n"
        R"(data: {"choices":[{"delta":{"reasoning_content":"the options"}}]})"
        "\n"
        R"(data: {"choices":[{"delta":{"content":"answer"},"finish_reason":"stop"}]})"
        "\n"
        "data: [DONE]\n";
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("think");
  std::vector<ChatMessage> history = {message};
  std::string streamed;
  std::string content;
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

TEST_CASE("ChatCompletionsProvider still retries a failure before any stream output",
          "[openai][streaming]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));
  harness.Underlying().SetRetryPolicy(ImmediatePolicy());

  int calls = 0;
  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    ++calls;
    if (calls == 1) {
      throw std::system_error{pu::llm::errc::provider_unavailable, "early failure"};
    }
    std::string chunk = R"(data: {"choices":[{"delta":{"content":"answer"}}]})"
                        "\n\n";
    cb(chunk.data(), chunk.size());
  };

  const ChatResult result = harness.Send();

  REQUIRE(calls == 2);
  REQUIRE(result.Content() == "answer");
}

TEST_CASE("ChatCompletionsProvider does not replay a reply after stream output reached the reader",
          "[openai][streaming]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));
  harness.Underlying().SetRetryPolicy(ImmediatePolicy());

  int calls = 0;
  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    ++calls;
    if (calls == 1) {
      std::string chunk = R"(data: {"choices":[{"delta":{"content":"half"}}]})"
                          "\n\n";
      cb(chunk.data(), chunk.size());
      throw std::system_error{pu::llm::errc::provider_unavailable, "late failure"};
    }
    std::string chunk = R"(data: {"choices":[{"delta":{"content":"again"}}]})"
                        "\n\n";
    cb(chunk.data(), chunk.size());
  };

  std::string content;
  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  ChatRequest request(history, {});
  request.on_output = [&](const pu::OutputEvent& event) { content += event.text; };

  try {
    harness->Chat(request);
    FAIL("expected the failure to be raised");
  } catch (const std::system_error& e) {
    REQUIRE(e.code() == pu::llm::errc::provider_unavailable);
    REQUIRE(std::string(e.what()).find("late failure") != std::string::npos);
  }

  REQUIRE(calls == 1);
  REQUIRE(content == "half");
}

TEST_CASE("ChatCompletionsProvider assembles one payload split over several data lines",
          "[openai][streaming]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        "data: {\"choices\":[{\"delta\":{\"content\":\n"
        "data: \"split answer\"}}]}\n"
        "\n"
        "data: [DONE]\n";
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.Content() == "split answer");
}

TEST_CASE("ChatCompletionsProvider reads a data field with no space", "[openai][streaming]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        "data:{\"choices\":[{\"delta\":{\"content\":\"bare\"}}]}\n"
        "data:[DONE]\n";
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.Content() == "bare");
}

TEST_CASE("ChatCompletionsProvider ignores the fields that name an event", "[openai][streaming]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        ": keep-alive\n"
        "event: message\n"
        "id: 7\n"
        "retry: 100\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\"ok\"}}]}\n"
        "\n"
        "data: [DONE]\n";
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.Content() == "ok");
}

TEST_CASE("ChatCompletionsProvider reads the counts a cached prompt is billed with", "[openai][usage]") {
  auto config = RemoteConfig("gpt-4o-mini");
  config.billing = {pu::products::BillingKind::kReported, "credit", "credits"};

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"(data: {"choices":[{"delta":{"content":"hi"}}]})"
        "\n"
        R"(data: {"choices":[],"usage":{"prompt_tokens":12,"completion_tokens":3,"total_tokens":15,"prompt_tokens_details":{"cached_tokens":9},"completion_tokens_details":{"reasoning_tokens":1},"credit":0.05}})"
        "\n"
        "data: [DONE]\n";
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.usage.has_value());
  REQUIRE(result.usage->total_tokens == 15);
  REQUIRE(result.usage->cached_tokens == 9);
  REQUIRE(result.usage->cost.has_value());
  REQUIRE(result.usage->cost->amount == 0.05);
  REQUIRE(result.usage->cost->unit == "credits");
}

TEST_CASE("ChatCompletionsProvider reads a cached prompt the product names at the top level",
          "[openai][usage]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"(data: {"choices":[],"usage":{"prompt_tokens":100,"completion_tokens":1,"prompt_cache_hit_tokens":96,"prompt_cache_miss_tokens":4}})"
        "\n"
        "data: [DONE]\n";
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.usage.has_value());
  REQUIRE(result.usage->cached_tokens == 96);
}

TEST_CASE("A shape renames the fields the reply is read from", "[openai][usage]") {
  auto config = RemoteConfig("nim-model");
  config.shape.reasoning_field = "reasoning";
  config.shape.content_field = "text";
  config.usage_shape.usage_field = "token_usage";
  config.usage_shape.prompt_tokens_field = "input_tokens";
  config.usage_shape.completion_tokens_field = "output_tokens";
  config.usage_shape.cached_token_fields = {{"", "cached_tokens"}};

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"(data: {"choices":[{"index":0,"delta":{"text":"hi","reasoning":"why"}}]})"
        "\n"
        R"(data: {"choices":[{"index":0,"finish_reason":"stop"}],"token_usage":{"input_tokens":7,"output_tokens":2,"cached_tokens":5}})"
        "\n"
        "data: [DONE]\n";
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.Content() == "hi");
  const std::vector<const OutputBlock*> reasoning = ReasoningOutputBlocks(result.output_blocks);
  REQUIRE(reasoning.size() == 1);
  REQUIRE(reasoning[0]->text == "why");
  REQUIRE(result.usage.has_value());
  REQUIRE(result.usage->prompt_tokens == 7);
  REQUIRE(result.usage->completion_tokens == 2);
  REQUIRE(result.usage->cached_tokens == 5);
}

TEST_CASE("The default shapes read the OpenAI field names", "[openai][usage]") {
  const llm::ResponseShape response;
  REQUIRE(response.content_field == "content");
  REQUIRE(response.reasoning_field == "reasoning_content");
  REQUIRE(response.finish_reason_field == "finish_reason");

  const products::UsageShape usage;
  REQUIRE(usage.usage_field == "usage");
  REQUIRE(usage.prompt_tokens_field == "prompt_tokens");
  REQUIRE(usage.completion_tokens_field == "completion_tokens");
  REQUIRE(usage.total_tokens_field == "total_tokens");
  REQUIRE(usage.cached_token_fields.size() == 3);
  REQUIRE(usage.cached_token_fields[0].parent == "prompt_tokens_details");
  REQUIRE(usage.cached_token_fields[0].field == "cached_tokens");
}

TEST_CASE("ChatCompletionsProvider leaves another protocol's usage fields unread", "[openai][usage]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"(data: {"choices":[],"usage":{"prompt_tokens":12,"completion_tokens":3,"cache_read_input_tokens":7,"input_tokens_details":{"cached_tokens":8}}})"
        "\n"
        "data: [DONE]\n";
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.usage.has_value());
  REQUIRE(result.usage->cached_tokens == 0);
}

TEST_CASE("The default shape reads a captured DeepSeek stream", "[openai][usage]") {
  auto config = RemoteConfig("deepseek-chat");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    const std::string chunk = ReadFixture("deepseek-chat.sse");
    cb(const_cast<char*>(chunk.data()), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.Content() == "pong");
  REQUIRE(result.finish_reason == "stop");
  REQUIRE(result.model == "deepseek-flash");
  REQUIRE(result.usage.has_value());
  REQUIRE(result.usage->prompt_tokens == 11);
  REQUIRE(result.usage->completion_tokens == 2);
  REQUIRE(result.usage->total_tokens == 13);
  REQUIRE(result.usage->cached_tokens == 0);
}

TEST_CASE("ChatCompletionsProvider reads the reply from one completion only", "[openai][streaming]") {
  auto config = RemoteConfig("gpt-4o-mini");

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::string chunk =
        R"(data: {"choices":[{"index":0,"delta":{"content":"asked"},"finish_reason":"stop"},{"index":1,"delta":{"content":"unasked"},"finish_reason":"stop"}]})"
        "\n"
        "data: [DONE]\n";
    cb(chunk.data(), chunk.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  auto result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.Content() == "asked");
  REQUIRE(result.finish_reason == "stop");
}

TEST_CASE("[openai] a reply that never carries finish_reason is reported, not assumed complete",
          "[openai]") {
  auto config = RemoteConfig("m");
  config.api_key = "k";

  Harness harness(std::move(config));

  harness.Mock().simulate_response = [](const std::string&, const std::string&,
                                   const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    const std::string frame =
        "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"hi\"},\"stop_reason\":\"length\"}]}\n\n"
        "data: [DONE]\n\n";
    cb(const_cast<char*>(frame.data()), frame.size());
  };

  ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  std::vector<ChatMessage> history = {message};
  const ChatResult result = harness->Chat(ChatRequest(history, {}));

  REQUIRE(result.Content() == "hi");
  REQUIRE(result.finish_reason.empty());
}


TEST_CASE("Fields the model does not read ride the turn as data", "[openai][unread]") {
  Harness harness(RemoteConfig());

  std::vector<std::string> chunks = {
      R"(data: {"choices":[{"delta":{"content":"Hello","annotations":[{"cite":"x"}]}}]})",
      R"(data: {"choices":[{"finish_reason":"stop"}],"safety_metadata":{"zone":"eu"},)"
      R"("usage":{"prompt_tokens":3,"completion_tokens":2,)"
      R"("completion_tokens_details":{"reasoning_tokens":9}}})",
      "data: [DONE]"};

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    for (const auto& chunk : chunks) {
      std::string data = chunk + "\n";
      cb(data.data(), data.size());
    }
  };

  const ChatResult result = harness.Send();

  // The unknown delta key and the unknown top-level key are recorded with their values;
  // the reasoning count the product reports beside the totals is carried as its own field.
  REQUIRE(result.unread.is_object());
  REQUIRE(result.unread.at("delta.annotations").is_array());
  REQUIRE(result.unread.at("safety_metadata").at("zone") == "eu");
  REQUIRE(result.usage.has_value());
  REQUIRE(result.usage->reasoning_tokens.value_or(0) == 9);
}

TEST_CASE("A finish reason the model does not know is recorded, not dropped", "[openai][unread]") {
  Harness harness(RemoteConfig());

  std::vector<std::string> chunks = {
      R"(data: {"choices":[{"delta":{"content":"Hi"}}]})",
      R"(data: {"choices":[{"finish_reason":"model_quota_exceeded"}]})",
      "data: [DONE]"};

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    for (const auto& chunk : chunks) {
      std::string data = chunk + "\n";
      cb(data.data(), data.size());
    }
  };

  const ChatResult result = harness.Send();
  REQUIRE(result.unread.at("choice.finish_reason") == "model_quota_exceeded");
}

// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "pu/core/json.hpp"
#include "llm/tool_argument_parser.hpp"
#include "llm/protocols/chat_completions/provider.hpp"
#include "llm/protocols/responses/provider.hpp"
#include "tests/mocks/provider_harness.hpp"

#include "pu/core/json.hpp"
#include "pu/llm/error.hpp"

#include <system_error>

using namespace pu;
using namespace pu::tests;
using namespace pu::llm;

void Play(MockHttpClient& mock, const std::vector<std::string>& events) {
  std::string chunk;
  for (const std::string& event : events) chunk += "data: " + event + "\n\n";
  mock.simulate_response = [chunk](const std::string&, const std::string&,
                                   const std::vector<std::string>&,
                                   std::function<size_t(char*, size_t)> cb) {
    cb(const_cast<char*>(chunk.data()), chunk.size());
  };
}

namespace {

ToolArgumentsParseResult Parse(const boost::json::value& field) {
  return ParseToolArguments(field);
}

}  // namespace

TEST_CASE("ParseToolArguments: object passes through unchanged", "[tool_argument_parser]") {
  const boost::json::value field = boost::json::object{{"a", 1}, {"b", "x"}};
  const ToolArgumentsParseResult r = Parse(field);
  REQUIRE(r.kind == ToolArgumentsKind::kObject);
  REQUIRE(r.value.is_object());
  REQUIRE(r.value.as_object().at("a") == 1);
  REQUIRE(r.raw.empty());
}

TEST_CASE("ParseToolArguments: array passes through unchanged", "[tool_argument_parser]") {
  const boost::json::value field = boost::json::array{1, "two", true};
  const ToolArgumentsParseResult r = Parse(field);
  REQUIRE(r.kind == ToolArgumentsKind::kObject);
  REQUIRE(r.value.is_array());
  REQUIRE(r.raw.empty());
}

TEST_CASE("ParseToolArguments: valid JSON string is parsed", "[tool_argument_parser]") {
  const boost::json::value field = boost::json::value(std::string("{\"a\": 1}"));
  const ToolArgumentsParseResult r = Parse(field);
  REQUIRE(r.kind == ToolArgumentsKind::kParsedJson);
  REQUIRE(r.value.is_object());
  REQUIRE(r.value.as_object().at("a") == 1);
  REQUIRE(r.raw.empty());
}

TEST_CASE("ParseToolArguments: JSON string containing a bare string is parsed",
          "[tool_argument_parser]") {
  const boost::json::value field = boost::json::value(std::string("\"hello\""));
  const ToolArgumentsParseResult r = Parse(field);
  REQUIRE(r.kind == ToolArgumentsKind::kParsedJson);
  REQUIRE(r.value.is_string());
  REQUIRE(boost::json::value_to<std::string>(r.value) == "hello");
}

TEST_CASE("ParseToolArguments: JSON string containing an object is parsed",
          "[tool_argument_parser]") {
  const boost::json::value field = boost::json::value(std::string("{\"a\":{}}"));
  const ToolArgumentsParseResult r = Parse(field);
  REQUIRE(r.kind == ToolArgumentsKind::kParsedJson);
  REQUIRE(r.value.is_object());
  REQUIRE(r.raw.empty());
}

TEST_CASE("ParseToolArguments: truncated JSON string is preserved as raw",
          "[tool_argument_parser]") {
  const boost::json::value field = boost::json::value(std::string("{\"a\":"));
  const ToolArgumentsParseResult r = Parse(field);
  REQUIRE(r.kind == ToolArgumentsKind::kRawString);
  REQUIRE(r.raw == "{\"a\":");
}

TEST_CASE("ParseToolArguments: non-JSON bare string is preserved as raw",
          "[tool_argument_parser]") {
  const boost::json::value field = boost::json::value(std::string("not json"));
  const ToolArgumentsParseResult r = Parse(field);
  REQUIRE(r.kind == ToolArgumentsKind::kRawString);
  REQUIRE(r.raw == "not json");
}

TEST_CASE("ParseToolArguments: empty string is invalid", "[tool_argument_parser]") {
  const boost::json::value field = boost::json::value(std::string(""));
  const ToolArgumentsParseResult r = Parse(field);
  REQUIRE(r.kind == ToolArgumentsKind::kInvalid);
  REQUIRE(r.value.is_null());
  REQUIRE(r.raw.empty());
}

TEST_CASE("ParseToolArguments: missing field is invalid", "[tool_argument_parser]") {
  const ToolArgumentsParseResult r = Parse(boost::json::value{});
  REQUIRE(r.kind == ToolArgumentsKind::kInvalid);
  REQUIRE(r.value.is_null());
}

TEST_CASE("ParseToolArguments: null is invalid", "[tool_argument_parser]") {
  const ToolArgumentsParseResult r = Parse(boost::json::value{});
  REQUIRE(r.kind == ToolArgumentsKind::kInvalid);
}

TEST_CASE("ParseToolArguments: number scalar is invalid", "[tool_argument_parser]") {
  const ToolArgumentsParseResult r = Parse(boost::json::value(42));
  REQUIRE(r.kind == ToolArgumentsKind::kInvalid);
  REQUIRE(r.value.is_null());
}

TEST_CASE("ParseToolArguments: boolean scalar is invalid", "[tool_argument_parser]") {
  const ToolArgumentsParseResult r = Parse(boost::json::value(true));
  REQUIRE(r.kind == ToolArgumentsKind::kInvalid);
  REQUIRE(r.value.is_null());
}

TEST_CASE("ParseToolArguments: string_view overload parses valid JSON",
          "[tool_argument_parser]") {
  const ToolArgumentsParseResult r = ParseToolArguments(std::string_view("{\"a\": 1}"));
  REQUIRE(r.kind == ToolArgumentsKind::kParsedJson);
  REQUIRE(r.value.is_object());
  REQUIRE(r.value.as_object().at("a") == 1);
  REQUIRE(r.raw.empty());
}

TEST_CASE("ParseToolArguments: string_view overload preserves invalid JSON as raw",
          "[tool_argument_parser]") {
  const ToolArgumentsParseResult r =
      ParseToolArguments(std::string_view("{\"a\":"));
  REQUIRE(r.kind == ToolArgumentsKind::kRawString);
  REQUIRE(r.raw == "{\"a\":");
}

TEST_CASE("ParseToolArguments: string_view overload preserves invalid UTF-8 as raw",
          "[tool_argument_parser]") {
  // Invalid UTF-8 sequence (0xFF 0xFE is not a valid UTF-8 start byte)
  const std::string invalid_utf8 = "\xff\xfe";
  const ToolArgumentsParseResult r =
      ParseToolArguments(std::string_view(invalid_utf8));
  REQUIRE(r.kind == ToolArgumentsKind::kRawString);
  REQUIRE(r.raw == invalid_utf8);
}

TEST_CASE("test_responses_object_arguments_accepted", "[tool_argument_parser][regression]") {
  using Harness = ProviderHarness<ResponsesProvider, ResponsesProvider::Config>;
  ResponsesProvider::Config config;
  config.model = "gpt-5";
  config.api_key = "test-key";
  config.protocol = products::Protocol::kResponses;
  config.address = "https://api.openai.com/v1";

  Harness harness(config);
  Play(harness.Mock(), {
      R"({"type":"response.output_item.added","item":{"type":"function_call","id":"fc_1","call_id":"call_1","name":"read_file"}})",
      R"({"type":"response.output_item.done","item":{"type":"function_call","id":"fc_1","call_id":"call_1","name":"read_file","arguments":{"path":"a.txt"}}})",
      R"({"type":"response.completed","response":{"status":"completed"}})",
  });

  const ChatResult result = harness.Send();
  REQUIRE(result.ToolCalls().size() == 1);
  REQUIRE(result.ToolCalls().front().name == "read_file");
  REQUIRE(result.ToolCalls().front().id == "call_1");
  REQUIRE(result.ToolCalls().front().arguments.is_object());
  REQUIRE(result.ToolCalls().front().arguments.as_object().at("path") == "a.txt");
}

TEST_CASE("test_chat_completions_truncated_tool_call_dropped",
          "[tool_argument_parser][regression]") {
  using Harness = ProviderHarness<ChatCompletionsProvider, ChatCompletionsProvider::Config>;
  ChatCompletionsProvider::Config config;
  config.model = "gpt-4o-mini";
  config.api_key = "test-key";
  config.protocol = products::Protocol::kChatCompletions;
  config.address = "https://api.openai.com/v1";

  Harness harness(config);
  Play(harness.Mock(), {
      R"({"choices":[{"index":0,"delta":{"tool_calls":[{"index":0,"id":"call_1","function":{"name":"read_file","arguments":"{\"path\":"}}]}}]})",
      // Intentionally omit [DONE] so saw_done_ stays false
  });

  const ChatResult result = harness.Send();
  REQUIRE(result.ToolCalls().size() == 0);
}

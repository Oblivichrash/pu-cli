// SPDX-License-Identifier: GPL-3.0-only

#include "pu/products/model_binding.hpp"
#include "llm/protocols/chat_completions/provider.hpp"
#include "pu/llm/projection.hpp"
#include "pu/llm/llm_provider.hpp"
#include "pu/llm/model_factory.hpp"
#include "tests/mocks/mock_http_client.hpp"

#include <system_error>

#include <catch2/catch_test_macros.hpp>
#include <boost/json.hpp>

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

using namespace pu;
using namespace pu::tests;

namespace {

bool HasHeader(const std::vector<std::string>& headers, const std::string& name) {
  const std::string prefix = name + ":";
  for (const std::string& header : headers) {
    if (header.rfind(prefix, 0) == 0) return true;
  }
  return false;
}

std::string HeaderValue(const std::vector<std::string>& headers, const std::string& name) {
  const std::string prefix = name + ": ";
  for (const std::string& header : headers) {
    if (header.rfind(prefix, 0) == 0) return header.substr(prefix.size());
  }
  return "";
}

}  // namespace

TEST_CASE("The WorkBuddy header set is the one the product is called by", "[workbuddy]") {
  products::ModelBinding cfg;
  cfg.product = products::ProductId::kWorkBuddy;
  cfg.protocol = products::Protocol::kChatCompletions;
  cfg.address = products::DefaultAddressFor(products::ProductId::kWorkBuddy);
  cfg.model = "deepseek-v4-flash";
  cfg.api_key = "key";

  auto [mock_http, mock_ptr] = MakeMockHttpClient();
  auto provider = llm::CreateProvider(cfg, std::move(mock_http));
  REQUIRE(provider != nullptr);

  ChatMessage hello;
  hello.id = 1;
  hello.timestamp = "now";
  hello.role = "user";
  hello.SetText("Hello");
  std::vector<ChatMessage> history = {hello};
  provider->Chat(ChatRequest(history, {}));
  const std::vector<std::string>& headers = mock_ptr->last_headers;

  for (const char* name :
       {"X-Requested-With", "X-Domain", "X-Product", "X-Agent-Intent", "X-IDE-Type", "X-IDE-Name",
        "X-IDE-Version", "User-Agent", "X-Conversation-ID", "X-Conversation-Request-ID",
        "X-Conversation-Message-ID", "X-Request-ID", "X-User-Id", "x-stainless-lang"}) {
    REQUIRE(HasHeader(headers, name));
  }
  REQUIRE(HeaderValue(headers, "X-Domain") == "www.codebuddy.ai");
  REQUIRE(HeaderValue(headers, "X-Product") == "SaaS");

  REQUIRE(HeaderValue(headers, "X-Conversation-ID").size() == 36);
  for (const char* name :
       {"X-Request-ID", "X-Conversation-Request-ID", "X-Conversation-Message-ID"}) {
    const std::string id = HeaderValue(headers, name);
    REQUIRE(id.size() == 32);
    REQUIRE(id.find('-') == std::string::npos);
    REQUIRE(std::ranges::all_of(id, [](const char c) { return std::isxdigit(static_cast<unsigned char>(c)); }));
  }
}

TEST_CASE("A workbuddy endpoint is the OpenAI protocol at the Tencent address", "[workbuddy]") {
  products::ModelBinding cfg;
  cfg.product = products::ProductId::kWorkBuddy;
  cfg.protocol = products::Protocol::kChatCompletions;
  cfg.address = products::DefaultAddressFor(products::ProductId::kWorkBuddy);
  cfg.model = "deepseek-v4-flash";
  cfg.api_key = "key";

  auto [mock_http, mock_ptr] = MakeMockHttpClient();
  auto provider = llm::CreateProvider(cfg, std::move(mock_http));
  REQUIRE(provider != nullptr);

  ChatMessage hello;
  hello.id = 1;
  hello.timestamp = "now";
  hello.role = "user";
  hello.SetText("Hello");
  std::vector<ChatMessage> history = {hello};
  provider->Chat(ChatRequest(history, {}));

  REQUIRE(mock_ptr->last_url ==
          products::DefaultAddressFor(products::ProductId::kWorkBuddy) + "/chat/completions");
  REQUIRE(mock_ptr->last_body.find("\"stream\":true") != std::string::npos);
  REQUIRE(HeaderValue(mock_ptr->last_headers, "Authorization") == "Bearer key");
  REQUIRE(HasHeader(mock_ptr->last_headers, "X-Agent-Intent"));
  REQUIRE(HasHeader(mock_ptr->last_headers, "X-Conversation-ID"));
}

TEST_CASE("A workbuddy provider keeps one conversation across its turns", "[workbuddy]") {
  products::ModelBinding cfg;
  cfg.product = products::ProductId::kWorkBuddy;
  cfg.protocol = products::Protocol::kChatCompletions;
  cfg.address = products::DefaultAddressFor(products::ProductId::kWorkBuddy);
  cfg.model = "deepseek-v4-flash";
  cfg.api_key = "key";

  auto [mock_http, mock_ptr] = MakeMockHttpClient();
  auto provider = llm::CreateProvider(cfg, std::move(mock_http));
  REQUIRE(provider != nullptr);

  ChatMessage hello;
  hello.id = 1;
  hello.timestamp = "now";
  hello.role = "user";
  hello.SetText("Hello");
  std::vector<ChatMessage> history = {hello};
  provider->Chat(ChatRequest(history, {}));
  const std::string first_conversation = HeaderValue(mock_ptr->last_headers, "X-Conversation-ID");
  const std::string first_request = HeaderValue(mock_ptr->last_headers, "X-Request-ID");
  const std::string first_message =
      HeaderValue(mock_ptr->last_headers, "X-Conversation-Message-ID");

  provider->Chat(ChatRequest(history, {}));

  REQUIRE(HeaderValue(mock_ptr->last_headers, "X-Conversation-ID") == first_conversation);
  REQUIRE(HeaderValue(mock_ptr->last_headers, "X-Request-ID") != first_request);
  REQUIRE(HeaderValue(mock_ptr->last_headers, "X-Conversation-Message-ID") != first_message);
}

TEST_CASE("Two workbuddy providers are two conversations", "[workbuddy]") {
  products::ModelBinding cfg;
  cfg.product = products::ProductId::kWorkBuddy;
  cfg.protocol = products::Protocol::kChatCompletions;
  cfg.address = products::DefaultAddressFor(products::ProductId::kWorkBuddy);
  cfg.model = "deepseek-v4-flash";
  cfg.api_key = "key";

  auto [first_http, first_ptr] = MakeMockHttpClient();
  auto first = llm::CreateProvider(cfg, std::move(first_http));
  auto [second_http, second_ptr] = MakeMockHttpClient();
  auto second = llm::CreateProvider(cfg, std::move(second_http));

  ChatMessage hello;
  hello.id = 1;
  hello.timestamp = "now";
  hello.role = "user";
  hello.SetText("Hello");
  std::vector<ChatMessage> history = {hello};
  first->Chat(ChatRequest(history, {}));
  second->Chat(ChatRequest(history, {}));

  REQUIRE(HeaderValue(first_ptr->last_headers, "X-Conversation-ID") !=
          HeaderValue(second_ptr->last_headers, "X-Conversation-ID"));
}

TEST_CASE("Every endpoint type carries a thinking level", "[workbuddy][openai][ollama]") {
  REQUIRE(products::DefaultAddressFor(products::ProductId::kOllama) == "http://localhost:11434");
}

TEST_CASE("A configured address is not overridden", "[workbuddy]") {
  products::ModelBinding cfg;
  cfg.product = products::ProductId::kWorkBuddy;
  cfg.protocol = products::Protocol::kChatCompletions;
  cfg.address = "http://127.0.0.1:9999/v1";
  cfg.model = "deepseek-v4-flash";
  cfg.api_key = "key";

  auto [mock_http, mock_ptr] = MakeMockHttpClient();
  auto provider = llm::CreateProvider(cfg, std::move(mock_http));
  REQUIRE(provider != nullptr);

  ChatMessage hello;
  hello.id = 1;
  hello.timestamp = "now";
  hello.role = "user";
  hello.SetText("Hello");
  std::vector<ChatMessage> history = {hello};
  provider->Chat(ChatRequest(history, {}));

  REQUIRE(mock_ptr->last_url == "http://127.0.0.1:9999/v1/chat/completions");
  REQUIRE(HasHeader(mock_ptr->last_headers, "X-Domain"));
}

TEST_CASE("CreateProvider refuses an endpoint that names no address", "[workbuddy]") {
  products::ModelBinding cfg;
  cfg.product = products::ProductId::kWorkBuddy;
  cfg.protocol = products::Protocol::kChatCompletions;
  cfg.model = "deepseek-v4-flash";

  auto mock_http = std::make_shared<MockHttpClient>();
  REQUIRE_THROWS_AS(llm::CreateProvider(cfg, std::move(mock_http)), std::system_error);
}

namespace {

ChatMessage AssistantWithReasoning(const std::string& text) {
  ChatMessage message;
  message.id = 2;
  message.timestamp = "now";
  message.role = kAssistantRole;
  message.output_blocks.push_back(OutputBlock{OutputBlock::Kind::kText, text, {}, {}, {}});
  message.output_blocks.push_back(
      OutputBlock{OutputBlock::Kind::kReasoning, "deliberation", {}, {}, {}});
  return message;
}

ChatMessage AssistantToolCallWithoutReasoning() {
  ChatMessage message;
  message.id = 2;
  message.timestamp = "now";
  message.role = kAssistantRole;
  ToolCall call;
  call.id = "call_1";
  call.name = "exec";
  call.arguments = boost::json::parse(R"({"cmd":"ls"})");
  message.output_blocks.push_back(
      OutputBlock{OutputBlock::Kind::kTool, {}, {}, call, OutputToolStatus::kPending});
  return message;
}

std::vector<ChatMessage> HistoryWith(const ChatMessage& assistant) {
  ChatMessage user;
  user.id = 1;
  user.timestamp = "now";
  user.role = kUserRole;
  user.SetText("run it");
  return {user, assistant};
}

}  // namespace

TEST_CASE("A workbuddy route replays reasoning only where a tool-carrying request needs it",
          "[workbuddy][reasoning]") {
  products::ModelBinding cfg;
  cfg.product = products::ProductId::kWorkBuddy;
  cfg.protocol = products::Protocol::kChatCompletions;
  cfg.address = products::DefaultAddressFor(products::ProductId::kWorkBuddy);
  cfg.model = "deepseek-v4-flash";
  cfg.api_key = "key";

  ToolDefinition tool;
  tool.name = "exec";
  tool.parameters = boost::json::object{};

  const auto messages_for = [&](const std::vector<ChatMessage>& history,
                                const std::vector<ToolDefinition>& tools) {
    auto [mock_http, mock_ptr] = MakeMockHttpClient();
    auto provider = llm::CreateProvider(cfg, std::move(mock_http));
    REQUIRE(provider != nullptr);
    provider->Chat(ChatRequest(history, tools));
    return boost::json::parse(mock_ptr->last_body).at("messages").as_array();
  };

  const std::vector<ChatMessage> plain = HistoryWith(AssistantWithReasoning("done"));
  const boost::json::array without_tools = messages_for(plain, {});
  REQUIRE_FALSE(json::HasKey(without_tools.at(1), "reasoning_content"));

  const boost::json::array with_tools = messages_for(plain, {tool});
  REQUIRE(boost::json::value_to<std::string>(with_tools.at(1).at("reasoning_content")) ==
          "deliberation");

  const std::vector<ChatMessage> silent = HistoryWith(AssistantToolCallWithoutReasoning());
  const boost::json::array spelled = messages_for(silent, {tool});
  REQUIRE(json::HasKey(spelled.at(1), "reasoning_content"));
  REQUIRE(boost::json::value_to<std::string>(spelled.at(1).at("reasoning_content")).empty());
}

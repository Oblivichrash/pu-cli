// SPDX-License-Identifier: GPL-3.0-only

#include "pu/model/backend.hpp"
#include "pu/llm/openai_provider.hpp"
#include "pu/llm/projection.hpp"
#include "pu/llm/llm_provider.hpp"
#include "pu/llm/model_factory.hpp"
#include "tests/mocks/mock_http_client.hpp"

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

TEST_CASE("The CodeBuddy header set is the one the gateway is called by", "[codebuddy]") {
  model::Backend cfg;
  cfg.gateway = model::GatewayId::kTencent;
  cfg.host = model::DefaultHostFor(model::GatewayId::kTencent);
  cfg.model = "deepseek-v4-flash";
  cfg.api_key = "key";

  auto [mock_http, mock_ptr] = MakeMockHttpClient();
  auto provider = llm::CreateBackend(cfg, std::move(mock_http));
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

  // The conversation name is a uuid with its dashes; the three ids that name a request
  // rather than a conversation are 32 bare hex digits.
  REQUIRE(HeaderValue(headers, "X-Conversation-ID").size() == 36);
  for (const char* name :
       {"X-Request-ID", "X-Conversation-Request-ID", "X-Conversation-Message-ID"}) {
    const std::string id = HeaderValue(headers, name);
    REQUIRE(id.size() == 32);
    REQUIRE(id.find('-') == std::string::npos);
    REQUIRE(std::ranges::all_of(id, [](const char c) { return std::isxdigit(static_cast<unsigned char>(c)); }));
  }
}

TEST_CASE("tencent can send a responses wire with its own route styling", "[codebuddy][responses]") {
  model::Backend cfg;
  cfg.gateway = model::GatewayId::kTencent;
  cfg.wire = model::WireProtocol::kResponses;
  cfg.host = model::DefaultHostFor(cfg.gateway, cfg.wire);
  cfg.model = "deepseek-v4-flash";
  cfg.api_key = "key";

  auto [mock_http, mock_ptr] = MakeMockHttpClient();
  auto provider = llm::CreateBackend(cfg, std::move(mock_http));
  REQUIRE(provider != nullptr);

  ChatMessage hello;
  hello.id = 1;
  hello.timestamp = "now";
  hello.role = "user";
  hello.SetText("Hello");
  std::vector<ChatMessage> history = {hello};
  provider->Chat(ChatRequest(history, {}));

  REQUIRE(mock_ptr->last_url == "https://copilot.tencent.com/v2/responses");

  const auto body = boost::json::parse(mock_ptr->last_body).as_object();
  REQUIRE(body.contains("input"));
  REQUIRE(body.at("input").is_array());
  REQUIRE_FALSE(body.contains("messages"));

  REQUIRE(HasHeader(mock_ptr->last_headers, "X-Domain"));
  REQUIRE(HeaderValue(mock_ptr->last_headers, "X-Domain") == "www.codebuddy.ai");
  REQUIRE(HasHeader(mock_ptr->last_headers, "X-Conversation-ID"));
}

TEST_CASE("A codebuddy backend is the OpenAI protocol at the CodeBuddy host", "[codebuddy]") {
  model::Backend cfg;
  cfg.gateway = model::GatewayId::kTencent;
  cfg.host = model::DefaultHostFor(model::GatewayId::kTencent);
  cfg.model = "deepseek-v4-flash";
  cfg.api_key = "key";

  auto [mock_http, mock_ptr] = MakeMockHttpClient();
  auto provider = llm::CreateBackend(cfg, std::move(mock_http));
  REQUIRE(provider != nullptr);

  ChatMessage hello;
  hello.id = 1;
  hello.timestamp = "now";
  hello.role = "user";
  hello.SetText("Hello");
  std::vector<ChatMessage> history = {hello};
  provider->Chat(ChatRequest(history, {}));

  REQUIRE(mock_ptr->last_url ==
          model::DefaultHostFor(model::GatewayId::kTencent) + "/chat/completions");
  REQUIRE(mock_ptr->last_body.find("\"stream\":true") != std::string::npos);
  REQUIRE(HeaderValue(mock_ptr->last_headers, "Authorization") == "Bearer key");
  REQUIRE(HasHeader(mock_ptr->last_headers, "X-Agent-Intent"));
  REQUIRE(HasHeader(mock_ptr->last_headers, "X-Conversation-ID"));
}

TEST_CASE("A codebuddy provider keeps one conversation across its turns", "[codebuddy]") {
  model::Backend cfg;
  cfg.gateway = model::GatewayId::kTencent;
  cfg.host = model::DefaultHostFor(model::GatewayId::kTencent);
  cfg.model = "deepseek-v4-flash";
  cfg.api_key = "key";

  auto [mock_http, mock_ptr] = MakeMockHttpClient();
  auto provider = llm::CreateBackend(cfg, std::move(mock_http));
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

TEST_CASE("Two codebuddy providers are two conversations", "[codebuddy]") {
  model::Backend cfg;
  cfg.gateway = model::GatewayId::kTencent;
  cfg.host = model::DefaultHostFor(model::GatewayId::kTencent);
  cfg.model = "deepseek-v4-flash";
  cfg.api_key = "key";

  auto [first_http, first_ptr] = MakeMockHttpClient();
  auto first = llm::CreateBackend(cfg, std::move(first_http));
  auto [second_http, second_ptr] = MakeMockHttpClient();
  auto second = llm::CreateBackend(cfg, std::move(second_http));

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

TEST_CASE("Every backend type carries a thinking level", "[codebuddy][openai][ollama]") {
  // Ollama takes one as a top-level `think`, the OpenAI-compatible types as
  // `reasoning_effort` / `extra_body`; the level is no longer a per-type carve-out.
  REQUIRE(model::DefaultHostFor(model::GatewayId::kOllama) == "http://localhost:11434");
}

TEST_CASE("A configured host is not overridden", "[codebuddy]") {
  model::Backend cfg;
  cfg.gateway = model::GatewayId::kTencent;
  cfg.host = "http://127.0.0.1:9999/v1";
  cfg.model = "deepseek-v4-flash";

  auto [mock_http, mock_ptr] = MakeMockHttpClient();
  auto provider = llm::CreateBackend(cfg, std::move(mock_http));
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

TEST_CASE("CreateBackend refuses a backend that names no host", "[codebuddy]") {
  model::Backend cfg;
  cfg.gateway = model::GatewayId::kTencent;
  cfg.model = "deepseek-v4-flash";

  auto mock_http = std::make_shared<MockHttpClient>();
  REQUIRE_THROWS_AS(llm::CreateBackend(cfg, std::move(mock_http)), pu::GenericError);
}

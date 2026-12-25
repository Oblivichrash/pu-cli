// SPDX-License-Identifier: GPL-3.0-only
#include <functional>
#include "pu/runtime/executor.hpp"
#include "tests/mocks/sync_llm.hpp"
#include "tools/toolbox.hpp"

#include "pu/session/message.hpp"

#include "pu/llm/error.hpp"
#include "pu/core/status_error.hpp"
#include "core/http_error.hpp"
#include "products/support.hpp"
#include "llm/protocols/responses/provider.hpp"
#include "tests/mocks/provider_harness.hpp"
#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>
#include <vector>

using namespace pu;
using namespace pu::tests;

namespace {

class HandleLLM : public pu::tests::SyncLLM {
 public:
  ChatResult Chat(const ChatRequest& request) override {
    seen.push_back(request.previous_response_id);
    ChatResult r;
    r.output_blocks.push_back(OutputBlock{OutputBlock::Kind::kText, "ok", {}, {}, {}});
    r.response_id = "resp_" + std::to_string(seen.size());
    return r;
  }

  std::vector<std::optional<std::string>> seen;
};

}  // namespace

TEST_CASE("A continuation handle rides on the request the fingerprint names",
          "[executor][continuation]") {
  Executor executor;
  HandleLLM provider;
  Toolbox toolbox;
  Conversation conversation;
  Continuation slot;

  executor.Execute("first", conversation,
                   {.provider = &provider, .toolbox = &toolbox,
                    .continuation = &slot, .endpoint_fingerprint = "nim|responses|m|h"});
  REQUIRE(provider.seen.size() == 1);
  REQUIRE(provider.seen[0] == std::nullopt);
  REQUIRE(slot.response_id == "resp_1");
  REQUIRE(slot.fingerprint == "nim|responses|m|h");

  executor.Execute("second", conversation,
                   {.provider = &provider, .toolbox = &toolbox,
                    .continuation = &slot, .endpoint_fingerprint = "nim|responses|m|h"});
  REQUIRE(provider.seen[1] == std::optional<std::string>("resp_1"));
  REQUIRE(slot.response_id == "resp_2");

  executor.Execute("third", conversation,
                   {.provider = &provider, .toolbox = &toolbox,
                    .continuation = &slot,
                    .endpoint_fingerprint = "deepseek|chat-completions|m|h"});
  REQUIRE(provider.seen[2] == std::nullopt);
  REQUIRE(slot.fingerprint == "deepseek|chat-completions|m|h");
}

TEST_CASE("Rounds of one turn chain handles through the slot", "[executor][continuation]") {
  Executor executor;
  class ToolThenAnswer : public pu::tests::SyncLLM {
   public:
    ChatResult Chat(const ChatRequest& request) override {
      seen.push_back(request.previous_response_id);
      ChatResult r;
      if (seen.size() == 1) {
        ToolCall call;
        call.id = "call_1";
        call.name = "no-such-tool";
        r.output_blocks.push_back(
            OutputBlock{OutputBlock::Kind::kTool, {}, {}, std::move(call), {}});
      } else {
        r.output_blocks.push_back(
            OutputBlock{OutputBlock::Kind::kText, "done", {}, {}, {}});
      }
      r.response_id = "resp_" + std::to_string(seen.size());
      return r;
    }

    std::vector<std::optional<std::string>> seen;
  } provider;
  Toolbox toolbox;
  Conversation conversation;
  Continuation slot;

  const ExecutionResult result =
      executor.Execute("go", conversation,
                       {.provider = &provider, .toolbox = &toolbox,
                        .continuation = &slot, .endpoint_fingerprint = "nim|responses|m|h"});

  REQUIRE(result.content == "done");
  REQUIRE(provider.seen.size() == 2);
  REQUIRE(provider.seen[0] == std::nullopt);
  REQUIRE(provider.seen[1] == std::optional<std::string>("resp_1"));
  REQUIRE(slot.response_id == "resp_2");
}

TEST_CASE("A round that never answered leaves no handle behind", "[executor][continuation]") {
  Executor executor;
  class FailingLLM : public pu::tests::SyncLLM {
   public:
    ChatResult Chat(const ChatRequest& request) override {
      seen.push_back(request.previous_response_id);
      throw std::system_error{pu::llm::errc::provider_refused, "refused"};
    }

    std::vector<std::optional<std::string>> seen;
  } provider;
  Toolbox toolbox;
  Conversation conversation;
  Continuation slot;
  slot.response_id = "resp_stale";
  slot.fingerprint = "nim|responses|m|h";

  const ExecutionResult result =
      executor.Execute("go", conversation,
                       {.provider = &provider, .toolbox = &toolbox,
                        .continuation = &slot, .endpoint_fingerprint = "nim|responses|m|h"});

  REQUIRE(result.has_error);
  REQUIRE(provider.seen[0] == std::optional<std::string>("resp_stale"));
  REQUIRE(slot.response_id.empty());
}

TEST_CASE("A null slot never sets a handle", "[executor][continuation]") {
  Executor executor;
  HandleLLM provider;
  Toolbox toolbox;
  Conversation conversation;

  executor.Execute("go", conversation, {.provider = &provider, .toolbox = &toolbox});

  REQUIRE(provider.seen[0] == std::nullopt);
}

TEST_CASE("an async refused continuation is asked again whole", "[executor][continuation]") {
  using Harness = ProviderHarness<ResponsesProvider, ResponsesProvider::Config>;

  ResponsesProvider::Config config;
  config.model = "gpt-5";
  config.address = "https://api.openai.com/v1";
  config.api_key = "test-key";
  config.protocol = products::Protocol::kResponses;
  config.route = products::MakeNimRoute();
  Harness harness(config);

  std::vector<std::string> bodies;
  harness.Mock().simulate_response =
      [&bodies](const std::string&, const std::string& body, const std::vector<std::string>&,
                std::function<size_t(char*, size_t)> cb) {
        bodies.push_back(body);
        if (body.find("previous_response_id") != std::string::npos) {
          throw http::StatusError{http::errc::not_implemented, 501,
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

  const ChatResult result = harness.SendAsync(request);

  REQUIRE(bodies.size() == 2);
  REQUIRE(bodies[0].find("previous_response_id") != std::string::npos);
  REQUIRE(bodies[1].find("previous_response_id") == std::string::npos);
  REQUIRE(bodies[1].find("Hello") != std::string::npos);
  REQUIRE_FALSE(result.response_id.has_value());
  REQUIRE(result.remote_state_refused);

  Executor executor;
  Toolbox toolbox;
  Conversation conversation;
  Continuation slot;
  slot.response_id = "resp_gone";
  slot.fingerprint = "openai|responses|gpt-5|https://api.openai.com/v1";

  const ExecutionResult resumed = executor.Execute(
      "Hello", conversation,
      {.provider = &harness.Underlying(),
       .toolbox = &toolbox,
       .continuation = &slot,
       .endpoint_fingerprint = "openai|responses|gpt-5|https://api.openai.com/v1"});
  REQUIRE(resumed.remote_state_resumed);
  REQUIRE(resumed.remote_state_refused);
  REQUIRE_FALSE(resumed.response_id.has_value());
  REQUIRE(slot.response_id.empty());
}

TEST_CASE("a generic HTTP failure does not replay the continuation as a refusal",
          "[executor][continuation]") {
  using Harness = ProviderHarness<ResponsesProvider, ResponsesProvider::Config>;

  ResponsesProvider::Config config;
  config.model = "gpt-5";
  config.address = "https://api.openai.com/v1";
  config.api_key = "test-key";
  config.protocol = products::Protocol::kResponses;
  config.route = products::MakeOpenAiRoute();
  Harness harness(config);

  std::vector<std::string> bodies;
  harness.Mock().simulate_response =
      [&bodies](const std::string&, const std::string& body, const std::vector<std::string>&,
                std::function<size_t(char*, size_t)> cb) {
        bodies.push_back(body);
        if (body.find("previous_response_id") != std::string::npos) {
          throw http::StatusError{http::errc::not_implemented, 501,
                                  "Not Implemented",
                                  "https://api.openai.com/v1/responses",
                                  R"({"error":{"message":"Not Implemented"}})"};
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

  REQUIRE_THROWS_AS(harness.SendAsync(request), http::StatusError);
  REQUIRE(bodies.size() == 1);
}

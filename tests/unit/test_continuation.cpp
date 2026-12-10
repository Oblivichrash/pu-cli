// SPDX-License-Identifier: GPL-3.0-only
#include "pu/runtime/executor.hpp"
#include "pu/agent_tools/toolbox.hpp"

#include "pu/session/message.hpp"

#include "pu/llm/error.hpp"
#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>
#include <vector>

using namespace pu;

namespace {

class HandleLLM : public LLMProvider {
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
                    .continuation = &slot, .endpoint_fingerprint = "nvidia|responses|m|h"});
  REQUIRE(provider.seen.size() == 1);
  REQUIRE(provider.seen[0] == std::nullopt);
  REQUIRE(slot.response_id == "resp_1");
  REQUIRE(slot.fingerprint == "nvidia|responses|m|h");

  executor.Execute("second", conversation,
                   {.provider = &provider, .toolbox = &toolbox,
                    .continuation = &slot, .endpoint_fingerprint = "nvidia|responses|m|h"});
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
  class ToolThenAnswer : public LLMProvider {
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
                        .continuation = &slot, .endpoint_fingerprint = "nvidia|responses|m|h"});

  REQUIRE(result.content == "done");
  REQUIRE(provider.seen.size() == 2);
  REQUIRE(provider.seen[0] == std::nullopt);
  REQUIRE(provider.seen[1] == std::optional<std::string>("resp_1"));
  REQUIRE(slot.response_id == "resp_2");
}

TEST_CASE("A round that never answered leaves no handle behind", "[executor][continuation]") {
  Executor executor;
  class FailingLLM : public LLMProvider {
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
  slot.fingerprint = "nvidia|responses|m|h";

  const ExecutionResult result =
      executor.Execute("go", conversation,
                       {.provider = &provider, .toolbox = &toolbox,
                        .continuation = &slot, .endpoint_fingerprint = "nvidia|responses|m|h"});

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

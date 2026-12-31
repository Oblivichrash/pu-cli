// SPDX-License-Identifier: GPL-3.0-only
#include "pu/runtime/executor.hpp"
#include "tests/mocks/sync_llm.hpp"

#include "pu/session/message.hpp"
#include "pu/session/session.hpp"
#include "tools/tool.hpp"
#include "tools/toolbox.hpp"
#include "pu/core/error.hpp"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "pu/core/cancellation.hpp"


using namespace pu;

namespace {

class EndlessLLM : public pu::tests::SyncLLM {
 public:
  ChatResult Chat(const ChatRequest& /*request*/) override {
    ++rounds;
    ChatResult r;
    ToolCall call;
    call.id = "call_" + std::to_string(rounds);
    call.name = "counting_tool";
    call.arguments = boost::json::object{};
    r.output_blocks.push_back(
        OutputBlock{OutputBlock::Kind::kTool, {}, {}, std::move(call), {}});
    return r;
  }

  int rounds = 0;
};

class CountingTool : public Tool {
 public:
  std::string Name() const override { return "counting_tool"; }
  std::string Description() const override { return "counts how often it ran"; }
  boost::json::value ParametersSchema() const override {
    return boost::json::object{{"type", "object"}};
  }
  std::string Execute(const boost::json::value& /*args*/, ToolContext& /*ctx*/) override {
    ++executions;
    return R"({"success":true,"blocked":false,"output":"ran","error":"","exit_code":0})";
  }

  int executions = 0;
};

std::function<bool()> StopsAfter(int go_ahead, int* seen = nullptr) {
  auto allowed = std::make_shared<std::atomic<int>>(go_ahead);
  return [allowed, seen]() {
    if (seen != nullptr) ++*seen;
    return allowed->fetch_sub(1) <= 0;
  };
}

}  // namespace

TEST_CASE("A stop read between rounds ends the turn before the next reply", "[executor][stop]") {
  Toolbox toolbox;
  auto counting = std::make_unique<CountingTool>();
  auto* counted = counting.get();
  toolbox.RegisterTool(std::move(counting));

  Executor executor;
  SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);

  EndlessLLM model;
  int asked = 0;
  executor.SetStopCheck(StopsAfter(2, &asked));

  Conversation ws;
  const ExecutionResult result = executor.Execute("go", ws, {.provider = &model, .tool_catalog = &toolbox});

  REQUIRE(counted->executions == 1);
  REQUIRE_FALSE(result.has_error);
  REQUIRE(result.content.empty());
}

TEST_CASE("A stop read before a tool call keeps the rest of that round's calls from running",
          "[executor][stop]") {
  class ThreeCallLLM : public pu::tests::SyncLLM {
   public:
    ChatResult Chat(const ChatRequest& /*request*/) override {
      ++rounds;
      if (rounds > 1) return {};
      ChatResult r;
      for (int i = 0; i < 3; ++i) {
        ToolCall call;
        call.id = "call_" + std::to_string(i);
        call.name = "counting_tool";
        call.arguments = boost::json::object{};
        r.output_blocks.push_back(
            OutputBlock{OutputBlock::Kind::kTool, {}, {}, std::move(call), {}});
      }
      return r;
    }
    int rounds = 0;
  };

  Toolbox toolbox;
  auto counting = std::make_unique<CountingTool>();
  auto* counted = counting.get();
  toolbox.RegisterTool(std::move(counting));

  Executor executor;
  SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);
  executor.SetStopCheck(StopsAfter(2));

  ThreeCallLLM model;
  Conversation ws;
  const ExecutionResult result = executor.Execute("go", ws, {.provider = &model, .tool_catalog = &toolbox});

  REQUIRE(counted->executions == 1);
  REQUIRE(result.tool_call_count == 1);
}

TEST_CASE("A cancelled turn keeps the reasoning and text it already emitted, in order",
          "[executor][stop][replay]") {
  class StreamingLLM : public pu::tests::SyncLLM {
   public:
    ChatResult Chat(const ChatRequest& request) override {
      request.on_output(ReasoningOutputEvent("first thought", true));
      request.on_output(ReasoningOutputEvent(" second thought", true));
      request.on_output(TextOutputEvent("partial answer", true));
      cancel_src_.Request();
      throw std::system_error{pu::core::errc::cancelled};
    }

    explicit StreamingLLM(CancellationSource cancel) : cancel_src_(std::move(cancel)) {}

   private:
    CancellationSource cancel_src_;
  };

  Toolbox toolbox;
  Executor executor;
  SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);
  auto cancel = CancellationSource{};
  StreamingLLM model(std::move(cancel));
  std::string streamed;

  Conversation ws;
  const ExecutionResult result = executor.Execute(
      "go", ws,
      {.provider = &model, .tool_catalog = &toolbox, .output_callback = [&](const OutputEvent& event) {
         if (event.kind == OutputEvent::Kind::kText) streamed.append(event.text);
       }});

  REQUIRE_FALSE(result.has_error);
  REQUIRE(streamed == "partial answer");
  const std::vector<ChatMessage> history = ws.History();
  REQUIRE(history.size() == 2);
  const std::vector<OutputBlock>& blocks = history.back().output_blocks;
  REQUIRE(blocks.size() == 3);
  CHECK(blocks[0].kind == OutputBlock::Kind::kReasoning);
  CHECK(blocks[0].text == "first thought");
  CHECK(blocks[1].kind == OutputBlock::Kind::kReasoning);
  CHECK(blocks[1].text == " second thought");
  CHECK(blocks[2].kind == OutputBlock::Kind::kText);
  CHECK(blocks[2].text == "partial answer");
}

TEST_CASE("A turn with no stop check runs to its own end", "[executor][stop]") {
  Toolbox toolbox;
  auto tracking = std::make_unique<CountingTool>();
  auto* counted = tracking.get();
  toolbox.RegisterTool(std::move(tracking));

  class OneCallLLM : public pu::tests::SyncLLM {
   public:
    ChatResult Chat(const ChatRequest& request) override {
      ++rounds;
      ChatResult r;
      if (rounds == 1) {
        ToolCall call;
        call.id = "call_1";
        call.name = "counting_tool";
        call.arguments = boost::json::object{};
        r.output_blocks.push_back(
            OutputBlock{OutputBlock::Kind::kTool, {}, {}, std::move(call), {}});
      } else {
        r.output_blocks.push_back(
            OutputBlock{OutputBlock::Kind::kText, "done", {}, {}, {}});
      }
      (void)request;
      return r;
    }
    int rounds = 0;
  };

  Executor executor;
  SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);

  OneCallLLM model;
  Conversation ws;
  const ExecutionResult result = executor.Execute("go", ws, {.provider = &model, .tool_catalog = &toolbox});

  REQUIRE(counted->executions == 1);
  REQUIRE(result.content == "done");
  REQUIRE_FALSE(result.has_error);
}

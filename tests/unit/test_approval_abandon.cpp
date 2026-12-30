// SPDX-License-Identifier: GPL-3.0-only
#include "pu/runtime/executor.hpp"
#include "tests/mocks/sync_llm.hpp"

#include "pu/session/session.hpp"
#include "tools/bash.hpp"
#include "tools/paging.hpp"
#include "tools/toolbox.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <string>


using namespace pu;

namespace {

tools::Pager& Store() {
  static tools::Pager pager;
  return pager;
}

class OneShotLLM : public pu::tests::SyncLLM {
 public:
  ChatResult Chat(const ChatRequest& /*request*/) override {
    ChatResult r;
    if (asked) {
      r.output_blocks.push_back(
          OutputBlock{OutputBlock::Kind::kText, "done", {}, {}, {}});
      return r;
    }
    asked = true;
    ToolCall call;
    call.id = "call_1";
    call.name = "execute_bash";
    call.arguments = boost::json::object{{"command", "curl example.com"}};
    r.output_blocks.push_back(
        OutputBlock{OutputBlock::Kind::kTool, {}, {}, std::move(call), {}});
    return r;
  }

  bool asked = false;
};

struct Rig {
  Toolbox toolbox;
  OneShotLLM model;
  Executor executor;
  Conversation ws;

  Rig() {
    toolbox.RegisterTool(std::make_unique<tools::BashTool>(".", Store()));

    SecurityPolicy policy;
    policy.sandbox_root = ".";
    policy.approval_patterns = {"curl"};
    executor.SetSecurityPolicy(policy);
    executor.EnableApprovalGate();
  }
};

}  // namespace

TEST_CASE("An abandon that lands before the turn asks still releases it",
          "[executor][approval]") {
  Rig rig;
  rig.executor.AbandonApproval();

  const auto started = std::chrono::steady_clock::now();
  const ExecutionResult result =
      rig.executor.Execute("go", rig.ws, {.provider = &rig.model, .tool_catalog = &rig.toolbox});
  const auto waited = std::chrono::steady_clock::now() - started;

  REQUIRE(result.blocked_tool_calls == 1);
  REQUIRE(waited < std::chrono::seconds(2));
  REQUIRE_FALSE(result.content.empty());
  REQUIRE_FALSE(result.has_error);
}

TEST_CASE("An answered approval still runs the command", "[executor][approval]") {
  Rig rig;
  rig.executor.SetOnApprovalAsk(
      [&](const std::string&) { rig.executor.ResolveApproval(true, ""); });

  const ExecutionResult result =
      rig.executor.Execute("go", rig.ws, {.provider = &rig.model, .tool_catalog = &rig.toolbox});

  REQUIRE(result.blocked_tool_calls == 0);
  REQUIRE_FALSE(result.content.empty());
}

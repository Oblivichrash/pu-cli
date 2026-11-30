// SPDX-License-Identifier: GPL-3.0-only
#include "pu/runtime/executor.hpp"
#include "pu/core/base.hpp"
#include "pu/session/session.hpp"
#include "pu/agent_tools/bash.hpp"
#include "pu/paging/paging.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <string>

// The approval ask is a frame on a socket, so the answer is something another machine has to
// produce. A page that closes, reloads, or loses its network between the question and the answer
// leaves the ask unanswerable, and the turn thread -- the only one a turn runs on -- is the thread
// that asked. These two tests hold that turn to a bound instead of a park, and they use the real
// `bash` gate rather than a stand-in that asks on the tool's behalf: the gate is what the tests
// are about.

using namespace pu;

namespace {

// The store is the session's; a test borrows one for as long as it runs.
paging::Pager& Store() {
  static paging::Pager pager;
  return pager;
}

// One gated command, then a plain answer: the shortest turn that reaches the gate.
class OneShotLLM : public LLMProvider {
 public:
  ChatResult Chat(const ChatRequest& /*request*/) override {
    ChatResult r;
    if (asked) {
      r.content = "done";
      return r;
    }
    asked = true;
    ToolCall call;
    call.id = "call_1";
    call.name = "execute_bash";
    call.arguments = boost::json::object{{"command", "curl example.com"}};
    r.tool_calls = {call};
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
    toolbox.RegisterTool(std::make_unique<agent_tools::BashTool>(".", Store()));

    config::SecurityPolicy policy;
    policy.sandbox_root = ".";
    policy.approval_patterns = {"curl"};
    executor.SetSecurityPolicy(policy);
    executor.EnableApprovalGate();
  }
};

}  // namespace

TEST_CASE("An abandon that lands before the turn asks still releases it",
          "[executor][approval]") {
  // The order the page actually produces: it closes after the tool call is chosen and before the
  // gate is reached. The abandon arrives when nothing is waiting yet, which a wake-up alone
  // cannot cover -- and is the case that would otherwise sit out the whole timeout.
  Rig rig;
  rig.executor.AbandonApproval();

  // No ask handler: a page that has already gone has none to send the frame to, and the gate
  // must still open on the abandon rather than park on a question nothing will answer.
  const auto started = std::chrono::steady_clock::now();
  const ExecutionResult result =
      rig.executor.Execute("go", rig.ws, {.provider = &rig.model, .toolbox = &rig.toolbox});
  const auto waited = std::chrono::steady_clock::now() - started;

  REQUIRE(result.blocked_tool_calls == 1);
  REQUIRE(waited < std::chrono::seconds(2));
  // The turn finishes rather than dying with the command: a refused ask is a tool result the
  // model reads, and the round after it produces the answer below.
  REQUIRE_FALSE(result.content.empty());
  // Spent on the one ask it was for, so the next turn is not refused for a page that came back.
  REQUIRE_FALSE(result.has_error);
}

TEST_CASE("An answered approval still runs the command", "[executor][approval]") {
  // The other side of the same wait: the flag that releases an abandoned turn must not release
  // one whose answer arrived, which is what an over-eager reset would do.
  Rig rig;
  rig.executor.SetOnApprovalAsk(
      [&](const std::string&) { rig.executor.ResolveApproval(true, ""); });

  const ExecutionResult result =
      rig.executor.Execute("go", rig.ws, {.provider = &rig.model, .toolbox = &rig.toolbox});

  REQUIRE(result.blocked_tool_calls == 0);
  REQUIRE_FALSE(result.content.empty());
}

// SPDX-License-Identifier: GPL-3.0-only

//
// The exit status of a run, checked where a caller reads it: `RunAsk` returns a number, so
// these cases drive it and look at the number. The contract is
// docs/errors.md#what-a-command-exits-with-and-what-it-prints — a script's remedy
// depends on which of these it got.
//
// The harness owns a temp workspace and a fake backend on a port of its own, so a case
// either points the turn at that backend (answered) or at nothing (unreachable).
//

#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <filesystem>
#include <string>

#include "pu/app/cli.hpp"
#include "pu/core/platform.hpp"
#include "pu/runtime/runtime.hpp"
#include "tests/mocks/serve_harness.hpp"

namespace {

// A port nothing listens on: the turn fails in the transport, which is the provider case.
constexpr int kClosedPort = 1;

}  // namespace

// What a turn that nothing could approve answers is a question about the executor and the
// tool, not about a provider: the policy refuses before a request is made. It is covered in
// test_approval_refusal.cpp, which needs no backend and no session to say the same thing.

TEST_CASE("A turn that answered exits 0", "[cli][exit]") {
  pu::tests::ServeHarness harness;
  REQUIRE(pu::cli::RunAsk("chat", "hello", harness.RuntimeRef()) == static_cast<int>(pu::cli::ExitCode::kOk));
}

TEST_CASE("A provider that could not be reached exits 2", "[cli][exit]") {
  pu::tests::ServeHarness harness;
  // `RunAsk` builds its own runtime, so the config on disk is what carries the port.
  pu::tests::WriteAgentsFile(harness.Home(), kClosedPort, "ollama");

  // `Runtime::Initialize` takes `.pu/agents.json` from the current directory before it asks
  // `FindConfigPath`, so a runtime built outside this harness's workspace reads whatever
  // `.pu/` the test process happens to be sitting in — on a machine with one, a table that
  // names a different agent than this case asks for. The working directory is the isolation
  // the runtime actually honours; `HOME` alone is not enough to supply one.
  pu::tests::ScopedWorkingDir in_workspace(harness.Home());
  pu::Runtime one_shot;
  REQUIRE(pu::cli::RunAsk("chat", "hello", one_shot) == static_cast<int>(pu::cli::ExitCode::kProvider));
}

TEST_CASE("A prompt that begins with a slash is a prompt in ask, a command in chat",
          "[cli][exit]") {
  pu::tests::ServeHarness harness;
  pu::tests::ScopedWorkingDir in_workspace(harness.Home());
  // The one flag that decides it, asked where it is decided rather than through a command: a
  // conversation has a command line, so `/help` there is a command and is answered without a
  // provider; `ask` is one question, and `/tmp/report.txt` is an ordinary thing to ask about.
  pu::Runtime& runtime = harness.RuntimeRef();
  const pu::ExecutionResult as_chat =
      runtime.ProcessInput("/help", nullptr, nullptr, {}, nullptr, nullptr, {}, /*commands=*/true);
  REQUIRE(as_chat.was_command);
  REQUIRE_FALSE(as_chat.has_error);

  const pu::ExecutionResult as_ask = runtime.ProcessInput("/definitely-not-a-command", nullptr,
                                                          nullptr, {}, nullptr, nullptr, {},
                                                          /*commands=*/false);
  // Not routed at all, so the router's "Unknown command" never appears: the turn went to a
  // provider with that text as its question, and the provider here is the closed port.
  REQUIRE_FALSE(as_ask.was_command);
}

TEST_CASE("A person stopping the process exits 4", "[cli][exit]") {
  pu::tests::ServeHarness harness;
  // What SIGINT sets. The status is asked of the run rather than of a result field, because
  // the signal reaches the process and not the turn.
  pu::tests::ScopedWorkingDir in_workspace(harness.Home());
  pu::platform::ShutdownToken()->store(true, std::memory_order_release);
  pu::Runtime one_shot;
  const int status = pu::cli::RunAsk("chat", "hello", one_shot);
  pu::platform::ShutdownToken()->store(false, std::memory_order_release);

  REQUIRE(status == static_cast<int>(pu::cli::ExitCode::kInterrupted));
}


// SPDX-License-Identifier: GPL-3.0-only

// The contract is docs/errors.md#what-a-command-exits-with-and-what-it-prints. Each case
// points the harness's backend at an answer or at a closed port.

#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <filesystem>
#include <string>

#include "pu/app/cli.hpp"
#include "pu/core/platform.hpp"
#include "pu/runtime/runtime.hpp"
#include "tests/mocks/serve_harness.hpp"

namespace {

constexpr int kClosedPort = 1;

}  // namespace

// A refused approval is the executor's question, not a provider's: test_approval_refusal.cpp.

TEST_CASE("A turn that answered exits 0", "[cli][exit]") {
  pu::tests::ServeHarness harness;
  REQUIRE(pu::cli::RunAsk("chat", "hello", harness.RuntimeRef()) == static_cast<int>(pu::cli::ExitCode::kOk));
}

TEST_CASE("A provider that could not be reached exits 2", "[cli][exit]") {
  pu::tests::ServeHarness harness;
  // `RunAsk` builds its own runtime, so the port must be in the file it will read.
  pu::tests::WriteAgentsFile(harness.Home(), kClosedPort, "ollama");

  // `Runtime::Initialize` reads `.pu/agents.json` from the current directory before consulting
  // `FindConfigPath`, so `HOME` alone does not isolate; the working directory does.
  pu::tests::ScopedWorkingDir in_workspace(harness.Home());
  pu::Runtime one_shot;
  REQUIRE(pu::cli::RunAsk("chat", "hello", one_shot) == static_cast<int>(pu::cli::ExitCode::kProvider));
}

TEST_CASE("A prompt that begins with a slash is a prompt in ask, a command in chat",
          "[cli][exit]") {
  pu::tests::ServeHarness harness;
  pu::tests::ScopedWorkingDir in_workspace(harness.Home());
  // The flag, asked where it is decided. `ask` asks one question, so a leading `/` there is
  // an ordinary thing to ask about.
  pu::Runtime& runtime = harness.RuntimeRef();
  const pu::ExecutionResult as_chat =
      runtime.ProcessInput("/help", nullptr, nullptr, {}, nullptr, nullptr, {}, /*commands=*/true);
  REQUIRE(as_chat.was_command);
  REQUIRE_FALSE(as_chat.has_error);

  const pu::ExecutionResult as_ask = runtime.ProcessInput("/definitely-not-a-command", nullptr,
                                                          nullptr, {}, nullptr, nullptr, {},
                                                          /*commands=*/false);
  REQUIRE_FALSE(as_ask.was_command);
}

TEST_CASE("A person stopping the process exits 4", "[cli][exit]") {
  pu::tests::ServeHarness harness;
  // What SIGINT sets. The signal reaches the process, not the turn, so there is no result.
  pu::tests::ScopedWorkingDir in_workspace(harness.Home());
  pu::platform::ShutdownToken()->store(true, std::memory_order_release);
  pu::Runtime one_shot;
  const int status = pu::cli::RunAsk("chat", "hello", one_shot);
  pu::platform::ShutdownToken()->store(false, std::memory_order_release);

  REQUIRE(status == static_cast<int>(pu::cli::ExitCode::kInterrupted));
}


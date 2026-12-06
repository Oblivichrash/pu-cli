// SPDX-License-Identifier: GPL-3.0-only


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


TEST_CASE("A turn that answered exits 0", "[cli][exit]") {
  pu::tests::ServeHarness harness;
  REQUIRE(pu::cli::RunAsk("hello", harness.RuntimeRef()) == static_cast<int>(pu::cli::ExitCode::kOk));
}

TEST_CASE("A provider that could not be reached exits 2", "[cli][exit]") {
  pu::tests::ServeHarness harness;
  pu::tests::WriteAgentsFile(harness.Home(), kClosedPort, "ollama");

  pu::tests::ScopedWorkingDir in_workspace(harness.Home());
  pu::Runtime one_shot;
  REQUIRE(pu::cli::RunAsk("hello", one_shot) == static_cast<int>(pu::cli::ExitCode::kProvider));
}

TEST_CASE("A prompt that begins with a slash is a prompt in ask, a command in chat",
          "[cli][exit]") {
  pu::tests::ServeHarness harness;
  pu::tests::ScopedWorkingDir in_workspace(harness.Home());
  pu::Runtime& runtime = harness.RuntimeRef();
  const pu::ExecutionResult as_chat =
      runtime.ProcessInput("/help", nullptr, nullptr, {}, nullptr, nullptr, {}, /*commands=*/true);
  REQUIRE(as_chat.was_command);
  REQUIRE_FALSE(as_chat.has_error);

  const pu::ExecutionResult as_ask = runtime.ProcessInput("/definitely-not-a-command", nullptr,
                                                          nullptr, {}, nullptr, nullptr, {},
false);
  REQUIRE_FALSE(as_ask.was_command);
}

TEST_CASE("A person stopping the process exits 4", "[cli][exit]") {
  pu::tests::ServeHarness harness;
  pu::tests::ScopedWorkingDir in_workspace(harness.Home());
  pu::platform::ShutdownToken()->store(true, std::memory_order_release);
  pu::Runtime one_shot;
  const int status = pu::cli::RunAsk("hello", one_shot);
  pu::platform::ShutdownToken()->store(false, std::memory_order_release);

  REQUIRE(status == static_cast<int>(pu::cli::ExitCode::kInterrupted));
}


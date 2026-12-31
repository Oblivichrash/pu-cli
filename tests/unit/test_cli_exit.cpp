// SPDX-License-Identifier: GPL-3.0-only


#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>

#include "app/runtime_assembler.hpp"
#include "cli/cli.hpp"
#include "cli/cli_output.hpp"
#include "cli/cli_status.hpp"
#include "pu/core/error.hpp"
#include "pu/core/platform.hpp"
#include "pu/core/provider_error.hpp"
#include "pu/runtime/runtime.hpp"
#include "tests/mocks/serve_harness.hpp"

namespace {

constexpr int kClosedPort = 1;

}  // namespace


TEST_CASE("A turn that answered exits 0", "[cli][exit]") {
  pu::tests::ServeHarness harness;
  REQUIRE(pu::cli::RunAsk("hello", harness.RuntimeRef()) == 0);
}

TEST_CASE("A provider that could not be reached exits 2", "[cli][exit]") {
  pu::tests::ServeHarness harness;
  pu::tests::WriteAgentsFile(harness.Home(), kClosedPort, "ollama");

  pu::tests::ScopedWorkingDir in_workspace(harness.Home());
  auto one_shot = pu::app::BuildRuntime(pu::Runtime::Options{});
  REQUIRE(pu::cli::RunAsk("hello", *one_shot) == 2);
}

TEST_CASE("A request this build refuses before it sends exits 1", "[cli][exit]") {
  pu::tests::ServeHarness harness;
  // An address with no scheme is refused by the URL reader before anything leaves: the
  // invocation is what is wrong, so no retry can help, and the exit says so.
  pu::tests::WriteAgentsFile(harness.Home(), kClosedPort, "ollama", "", "", 0, "", {},
                             "not an address at all");

  pu::tests::ScopedWorkingDir in_workspace(harness.Home());
  auto one_shot = pu::app::BuildRuntime(pu::Runtime::Options{});
  REQUIRE(pu::cli::RunAsk("hello", *one_shot) == 1);
}

TEST_CASE("A refusal no retry mends exits 1, the rest of a failed turn exits 2",
          "[cli][exit]") {
  const bool was_set = pu::platform::ShutdownRequested();
  pu::platform::ShutdownToken().Reset();

  pu::ExecutionResult result;
  result.has_error = true;

  result.error_code = pu::core::make_provider_error_code(pu::core::provider_errc::provider_refused);
  CHECK(pu::cli::detail::StatusForAsk(result) == 2);
  result.error_code = std::error_code(ECONNREFUSED, std::system_category());
  CHECK(pu::cli::detail::StatusForAsk(result) == 2);

  // An address this build refuses before sending, and a turn the product or its protocol
  // cannot carry: the same request would fail the same way again.
  result.error_code = pu::core::make_error_code(pu::core::errc::invalid_url);
  CHECK(pu::cli::detail::StatusForAsk(result) == 1);
  result.error_code = pu::core::make_error_code(pu::core::errc::invalid_request);
  CHECK(pu::cli::detail::StatusForAsk(result) == 1);
  result.error_code = pu::core::make_provider_error_code(pu::core::provider_errc::not_supported);
  CHECK(pu::cli::detail::StatusForAsk(result) == 1);

  if (was_set) pu::platform::ShutdownToken().Request(); else pu::platform::ShutdownToken().Reset();
}

TEST_CASE("A blocking turn keeps the async error classification", "[cli][exit]") {
  pu::tests::ServeHarness harness;
  pu::tests::WriteAgentsFile(harness.Home(), kClosedPort, "ollama", "", "", 0, "", {},
                             "not an address at all");

  pu::tests::ScopedWorkingDir in_workspace(harness.Home());
  auto runtime = pu::app::BuildRuntime(pu::Runtime::Options{});
  runtime->Initialize();

  const pu::ExecutionResult direct = runtime->ProcessInput("hello", pu::CancellationToken::None(), nullptr,
                                                          pu::CancellationToken::None(), {}, false);
  REQUIRE(direct.has_error);
  REQUIRE(direct.error_code == pu::core::errc::invalid_url);
  REQUIRE(pu::cli::detail::StatusForAsk(direct) == 1);

  runtime->Shutdown();
}

TEST_CASE("A prompt that begins with a slash is a prompt in ask, a command in chat",
          "[cli][exit]") {
  pu::tests::ServeHarness harness;
  pu::tests::ScopedWorkingDir in_workspace(harness.Home());
  pu::Runtime& runtime = harness.RuntimeRef();
  const pu::ExecutionResult as_chat =
      runtime.ProcessInput("/help", pu::CancellationToken::None(), nullptr, pu::CancellationToken::None(), {}, true);
  REQUIRE(as_chat.was_command);
  REQUIRE_FALSE(as_chat.has_error);

  const pu::ExecutionResult as_ask = runtime.ProcessInput("/definitely-not-a-command", pu::CancellationToken::None(), nullptr,
                                                          pu::CancellationToken::None(), {}, false);
  REQUIRE_FALSE(as_ask.was_command);
}

TEST_CASE("A person stopping the process exits 4", "[cli][exit]") {
  pu::tests::ServeHarness harness;
  pu::tests::ScopedWorkingDir in_workspace(harness.Home());
  pu::platform::ShutdownToken().Request();
  auto one_shot = pu::app::BuildRuntime(pu::Runtime::Options{});
  const int status = pu::cli::RunAsk("hello", *one_shot);
  pu::platform::ShutdownToken().Reset();

  REQUIRE(status == 4);
}


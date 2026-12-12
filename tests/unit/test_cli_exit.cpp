// SPDX-License-Identifier: GPL-3.0-only


#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>

#include "pu/cli/cli.hpp"
#include "cli/cli_output.hpp"
#include "cli/cli_status.hpp"
#include "pu/core/error.hpp"
#include "pu/core/platform.hpp"
#include "pu/llm/error.hpp"
#include "pu/net/error.hpp"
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
  pu::Runtime one_shot;
  REQUIRE(pu::cli::RunAsk("hello", one_shot) == 2);
}

TEST_CASE("A request this build refuses before it sends exits 1", "[cli][exit]") {
  pu::tests::ServeHarness harness;
  // An address with no scheme is refused by the URL reader before anything leaves: the
  // invocation is what is wrong, so no retry can help, and the exit says so.
  pu::tests::WriteAgentsFile(harness.Home(), kClosedPort, "ollama", "", "", 0, "", {},
                             "not an address at all");

  pu::tests::ScopedWorkingDir in_workspace(harness.Home());
  pu::Runtime one_shot;
  REQUIRE(pu::cli::RunAsk("hello", one_shot) == 1);
}

TEST_CASE("A refusal no retry mends exits 1, the rest of a failed turn exits 2",
          "[cli][exit]") {
  const bool was_set = pu::platform::ShutdownRequested();
  pu::platform::ShutdownToken()->store(false, std::memory_order_release);

  pu::ExecutionResult result;
  result.has_error = true;

  result.error_code = pu::llm::make_error_code(pu::llm::errc::provider_refused);
  CHECK(pu::cli::detail::StatusForAsk(result) == 2);
  result.error_code = pu::net::make_error_code(pu::net::errc::unreachable);
  CHECK(pu::cli::detail::StatusForAsk(result) == 2);

  // An address this build refuses before sending, and a turn the vendor or its protocol
  // cannot carry: the same request would fail the same way again.
  result.error_code = pu::core::make_error_code(pu::core::errc::invalid_url);
  CHECK(pu::cli::detail::StatusForAsk(result) == 1);
  result.error_code = pu::net::make_error_code(pu::net::errc::invalid_request);
  CHECK(pu::cli::detail::StatusForAsk(result) == 1);
  result.error_code = pu::llm::make_error_code(pu::llm::errc::not_supported);
  CHECK(pu::cli::detail::StatusForAsk(result) == 1);

  pu::platform::ShutdownToken()->store(was_set, std::memory_order_release);
}

TEST_CASE("A prompt that begins with a slash is a prompt in ask, a command in chat",
          "[cli][exit]") {
  pu::tests::ServeHarness harness;
  pu::tests::ScopedWorkingDir in_workspace(harness.Home());
  pu::Runtime& runtime = harness.RuntimeRef();
  const pu::ExecutionResult as_chat =
      runtime.ProcessInput("/help", nullptr, nullptr, nullptr, {}, /*commands=*/true);
  REQUIRE(as_chat.was_command);
  REQUIRE_FALSE(as_chat.has_error);

  const pu::ExecutionResult as_ask = runtime.ProcessInput("/definitely-not-a-command", nullptr, nullptr,
                                                          nullptr, {}, false);
  REQUIRE_FALSE(as_ask.was_command);
}

TEST_CASE("A person stopping the process exits 4", "[cli][exit]") {
  pu::tests::ServeHarness harness;
  pu::tests::ScopedWorkingDir in_workspace(harness.Home());
  pu::platform::ShutdownToken()->store(true, std::memory_order_release);
  pu::Runtime one_shot;
  const int status = pu::cli::RunAsk("hello", one_shot);
  pu::platform::ShutdownToken()->store(false, std::memory_order_release);

  REQUIRE(status == 4);
}


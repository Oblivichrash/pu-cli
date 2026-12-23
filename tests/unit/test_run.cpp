// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/cancellation.hpp"
#include "pu/core/platform.hpp"
#include "pu/core/process.hpp"
#include "tests/mocks/test_helpers.hpp"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>

using namespace pu::core;

namespace {

std::filesystem::path LinesFile(const std::filesystem::path& dir, std::size_t count) {
  const auto path = dir / "lines.txt";
  std::ofstream out(path);
  for (std::size_t i = 1; i <= count; ++i) out << "line " << i << "\n";
  return path;
}

}  // namespace

TEST_CASE("Run runs a simple command", "[exec]") {
  const auto ran = Run("echo hello", pu::CancellationToken::None(), "", 0);
  REQUIRE(ran.verdict.exit_code == 0);
  REQUIRE(ran.verdict.ok);
  REQUIRE(ran.verdict.error.empty());
  REQUIRE(ran.captured.text.find("hello") != std::string::npos);
}

TEST_CASE("Run passes a compound command to the shell", "[exec]") {
#ifdef _WIN32
  const auto ran = Run("echo hello | findstr hello", pu::CancellationToken::None(), "", 0);
  REQUIRE(ran.verdict.exit_code == 0);
  REQUIRE(ran.captured.text.find("hello") != std::string::npos);
#else
  const auto ran = Run("echo hello | tr a-z A-Z", pu::CancellationToken::None(), "", 0);
  REQUIRE(ran.verdict.exit_code == 0);
  REQUIRE(ran.captured.text.find("HELLO") != std::string::npos);
#endif
}

#ifndef _WIN32
TEST_CASE("Run runs a compound command with semicolons and redirection", "[exec]") {
  const auto ran = Run("which g++ 2>&1; ls /usr/bin/g++ 2>&1", pu::CancellationToken::None(), "", 0);
  REQUIRE(ran.verdict.exit_code == 0);
  REQUIRE_FALSE(ran.captured.text.empty());
  REQUIRE(ran.captured.text.find("g++") != std::string::npos);
}
#endif

TEST_CASE("Run describes a failing command rather than only its code", "[exec]") {
  const auto ran = Run("false", pu::CancellationToken::None(), "", 0);
  REQUIRE_FALSE(ran.verdict.ok);
  REQUIRE(ran.verdict.exit_code != 0);
  REQUIRE(ran.verdict.error.find("Command failed") != std::string::npos);
}

TEST_CASE("Run merges stderr into the same stream", "[exec]") {
  const auto ran = Run("ls /nonexistent_path_pu_test 2>&1", pu::CancellationToken::None(), "", 0);
  REQUIRE_FALSE(ran.verdict.ok);
  REQUIRE_FALSE(ran.captured.text.empty());
}

TEST_CASE("A budget keeps only the bytes it allows", "[exec]") {
  pu::tests::ScopedTempDir dir("pu_capture");
  const auto file = LinesFile(dir.Path(), 200);

  const auto ran = Run(pu::tests::PrintFileCommand(file.string()), pu::CancellationToken::None(), "", 256);

  REQUIRE(ran.verdict.exit_code == 0);
  REQUIRE(ran.captured.extent.truncated());
  REQUIRE(ran.captured.extent.bytes > 256);
  REQUIRE(ran.captured.extent.lines == 200);
  REQUIRE(ran.captured.extent.retained < 200);
  REQUIRE(ran.captured.text.size() <= 256);
  REQUIRE(ran.captured.text.back() == '\n');
  REQUIRE(ran.captured.text.rfind("line 1\n", 0) == 0);
}

TEST_CASE("A budget spent on the end keeps the newest lines", "[exec]") {
  pu::tests::ScopedTempDir dir("pu_capture_end");
  const auto file = LinesFile(dir.Path(), 200);

  const auto ran =
      Run(pu::tests::PrintFileCommand(file.string()), pu::CancellationToken::None(), "", 256, Keep::kEnd);

  REQUIRE(ran.verdict.exit_code == 0);
  REQUIRE(ran.captured.extent.truncated());
  REQUIRE(ran.captured.extent.lines == 200);
  REQUIRE(ran.captured.text.size() <= 256);
  REQUIRE(ran.captured.text.rfind("line 200\n") != std::string::npos);
  REQUIRE(ran.captured.text.front() != '\n');
  REQUIRE(ran.captured.extent.skipped() > 0);
  REQUIRE(ran.captured.extent.skipped() + ran.captured.extent.retained == 200);
}

TEST_CASE("No budget keeps everything", "[exec]") {
  pu::tests::ScopedTempDir dir("pu_capture_all");
  const auto file = LinesFile(dir.Path(), 200);

  const auto ran = Run(pu::tests::PrintFileCommand(file.string()), pu::CancellationToken::None(), "", 0);

  REQUIRE(ran.verdict.exit_code == 0);
  REQUIRE_FALSE(ran.captured.extent.truncated());
  REQUIRE(ran.captured.extent.lines == 200);
  REQUIRE(ran.captured.extent.retained == 200);
  REQUIRE(ran.captured.text.size() == ran.captured.extent.bytes);
}

#ifndef _WIN32
TEST_CASE("A command that keeps printing is stopped by its stop token", "[exec][stop]") {
  auto stop_token = pu::CancellationSource{};
  stop_token.Reset();
  std::thread stopper([&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    stop_token.Request();
  });

  const auto started = std::chrono::steady_clock::now();
  const auto ran = Run("while true; do echo tick; sleep 0.1; done", stop_token.Token(), "", 0);
  const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::steady_clock::now() - started)
                              .count();
  stopper.join();

  REQUIRE(ran.verdict.stopped);
  REQUIRE(ran.verdict.exit_code == -1);
  REQUIRE(elapsed_ms < 5000);
}

TEST_CASE("A silent command that never returns is killed too", "[exec][stop]") {
  auto stop_token = pu::CancellationSource{};
  stop_token.Reset();
  std::thread stopper([&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    stop_token.Request();
  });

  const auto started = std::chrono::steady_clock::now();
  const auto ran = Run("sleep 60", stop_token.Token(), "", 0);
  const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::steady_clock::now() - started)
                              .count();
  stopper.join();

  REQUIRE(ran.verdict.stopped);
  REQUIRE(elapsed_ms < 5000);
}
#endif

TEST_CASE("A shutdown request is a one-way trap the token and the flag agree on",
          "[platform][signal]") {
  const bool was_set = pu::platform::ShutdownRequested();
  pu::platform::ShutdownToken().Reset();
  REQUIRE_FALSE(pu::platform::ShutdownRequested());

  pu::platform::ShutdownToken().Request();

  REQUIRE(pu::platform::ShutdownRequested());
  REQUIRE(pu::platform::ShutdownRequested());
  if (was_set) pu::platform::ShutdownToken().Request(); else pu::platform::ShutdownToken().Reset();
}

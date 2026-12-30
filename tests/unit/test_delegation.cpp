// SPDX-License-Identifier: GPL-3.0-only
#include "app/runtime_assembler.hpp"
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>

#include "pu/runtime/runtime.hpp"
#include "tests/mocks/test_helpers.hpp"

namespace {

namespace fs = std::filesystem;

bool Says(const std::string& text, const std::string& words) {
  return text.find(words) != std::string::npos;
}

}  // namespace

TEST_CASE("a delegated directory needs agents.json", "[delegation]") {
  const pu::tests::ScopedTempDir root("pu_delegation_no_table");
  pu::Runtime runtime = pu::app::BuildRuntime(pu::Runtime::Options{});
  runtime.SetWorkspaceRoot(root.Path());

  pu::Delegation request;
  request.prompt = "hello";
  const auto result = runtime.Delegate(request);

  REQUIRE(Says(result.error, "no .pu/agents.json"));
  REQUIRE(Says(result.error, "edit"));
}

TEST_CASE("a named delegate resolves to the child directory that carries it", "[delegation]") {
  const pu::tests::ScopedTempDir root("pu_delegation_named_child");
  fs::create_directories(root.Path() / "reviewer" / ".pu");

  pu::Runtime parent = pu::app::BuildRuntime(pu::Runtime::Options{});
  parent.SetWorkspaceRoot(root.Path());

  pu::Delegation request;
  request.agent = "reviewer";
  request.prompt = "hello";
  const auto result = parent.Delegate(request);

  REQUIRE(Says(result.error, "reviewer"));
  REQUIRE(Says(result.error, "no .pu/agents.json"));
}

TEST_CASE("a child table must name the agent the caller asked for", "[delegation]") {
  const pu::tests::ScopedTempDir root("pu_delegation_wrong_child");
  fs::create_directories(root.Path() / "reviewer" / ".pu");
  std::ofstream file(root.Path() / "reviewer" / ".pu" / "agents.json");
  file << R"({"name":"other","model_binding":{"product": "ollama", "protocol": "ollama-native","model":"unused","context_window":8192}})";
  file.close();

  pu::Runtime parent = pu::app::BuildRuntime(pu::Runtime::Options{});
  parent.SetWorkspaceRoot(root.Path());

  pu::Delegation request;
  request.agent = "reviewer";
  request.prompt = "hello";
  const auto result = parent.Delegate(request);

  REQUIRE(Says(result.error, "describes 'other'"));
  REQUIRE(Says(result.error, "not requested agent 'reviewer'"));
}

TEST_CASE("a workspace that has not said yes is refused rather than answered", "[delegation]") {
  const pu::tests::ScopedTempDir root("pu_delegation_closed_child");
  fs::create_directories(root.Path() / "reviewer" / ".pu");
  std::ofstream file(root.Path() / "reviewer" / ".pu" / "agents.json");
  file << R"({"name":"reviewer","model_binding":{"product": "ollama", "protocol": "ollama-native","model":"unused","context_window":8192}})";
  file.close();

  pu::Runtime parent = pu::app::BuildRuntime(pu::Runtime::Options{});
  parent.SetWorkspaceRoot(root.Path());

  pu::Delegation request;
  request.agent = "reviewer";
  request.prompt = "hello";
  const auto result = parent.Delegate(request);

  REQUIRE(Says(result.error, "does not accept delegation"));
  REQUIRE(Says(result.error, "delegation: closed"));
}

TEST_CASE("a workspace that accepts delegation is asked", "[delegation]") {
  const pu::tests::ScopedTempDir root("pu_delegation_open_child");
  fs::create_directories(root.Path() / "reviewer" / ".pu");
  std::ofstream file(root.Path() / "reviewer" / ".pu" / "agents.json");
  file << R"({"name":"reviewer","delegation":"open","model_binding":{"product": "ollama", "protocol": "ollama-native","model":"unused","address":"no-scheme","context_window":8192}})";
  file.close();

  pu::Runtime parent = pu::app::BuildRuntime(pu::Runtime::Options{});
  parent.SetWorkspaceRoot(root.Path());

  pu::Delegation request;
  request.agent = "reviewer";
  request.prompt = "hello";
  const auto result = parent.Delegate(request);

  REQUIRE_FALSE(Says(result.error, "does not accept delegation"));
  REQUIRE(result.agent == "reviewer");
  REQUIRE(result.model == "unused");
}

TEST_CASE("a named delegate refuses a path", "[delegation]") {
  const pu::tests::ScopedTempDir root("pu_delegation_named_path");
  pu::Runtime parent = pu::app::BuildRuntime(pu::Runtime::Options{});
  parent.SetWorkspaceRoot(root.Path());

  pu::Delegation request;
  request.agent = "../outside";
  request.prompt = "hello";
  const auto result = parent.Delegate(request);

  REQUIRE(Says(result.error, "child directory name, not a path"));
}

TEST_CASE("a delegate outside this workspace is asked at its own path", "[delegation]") {
  const pu::tests::ScopedTempDir workspace("pu_delegation_parent");
  const pu::tests::ScopedTempDir elsewhere("pu_delegation_elsewhere");
  fs::create_directories(workspace.Path());
  fs::create_directories(elsewhere.Path() / ".pu");
  std::ofstream file(elsewhere.Path() / ".pu" / "agents.json");
  file << R"({"name":"helper","delegation":"open","model_binding":{"product":"ollama","protocol":"ollama-native","model":"unused","address":"no-scheme","context_window":8192}})";
  file.close();

  pu::Runtime parent = pu::app::BuildRuntime(pu::Runtime::Options{});
  parent.SetWorkspaceRoot(workspace.Path());

  pu::Delegation request;
  request.dir = elsewhere.Path();
  request.prompt = "hello";
  const auto result = parent.Delegate(request);

  REQUIRE_FALSE(Says(result.error, "does not accept delegation"));
  REQUIRE(result.agent == "helper");
  REQUIRE(result.model == "unused");
}

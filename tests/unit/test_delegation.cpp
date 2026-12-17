// SPDX-License-Identifier: GPL-3.0-only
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
  const fs::path root = pu::tests::UniqueTempPath("pu_delegation_no_table");
  fs::create_directories(root);

  pu::Runtime runtime;
  runtime.SetWorkspaceRoot(root);

  pu::Delegation request;
  request.prompt = "hello";
  const pu::DelegationResult result = runtime.Delegate(request);

  REQUIRE(Says(result.error, "no .pu/agents.json"));
  REQUIRE(Says(result.error, "write_file"));

  fs::remove_all(root);
}

TEST_CASE("a named delegate resolves to the child directory that carries it", "[delegation]") {
  const fs::path root = pu::tests::UniqueTempPath("pu_delegation_named_child");
  fs::create_directories(root / "reviewer" / ".pu");

  pu::Runtime parent;
  parent.SetWorkspaceRoot(root);

  pu::Delegation request;
  request.agent = "reviewer";
  request.prompt = "hello";
  const pu::DelegationResult result = parent.Delegate(request);

  REQUIRE(Says(result.error, "reviewer"));
  REQUIRE(Says(result.error, "no .pu/agents.json"));

  fs::remove_all(root);
}

TEST_CASE("a child table must name the agent the caller asked for", "[delegation]") {
  const fs::path root = pu::tests::UniqueTempPath("pu_delegation_wrong_child");
  fs::create_directories(root / "reviewer" / ".pu");
  std::ofstream file(root / "reviewer" / ".pu" / "agents.json");
  file << R"({"name":"other","model_binding":{"product": "ollama", "protocol": "ollama-native","model":"unused"}})";
  file.close();

  pu::Runtime parent;
  parent.SetWorkspaceRoot(root);

  pu::Delegation request;
  request.agent = "reviewer";
  request.prompt = "hello";
  const pu::DelegationResult result = parent.Delegate(request);

  REQUIRE(Says(result.error, "describes 'other'"));
  REQUIRE(Says(result.error, "not requested agent 'reviewer'"));

  fs::remove_all(root);
}

TEST_CASE("a workspace that has not said yes is refused rather than answered", "[delegation]") {
  const fs::path root = pu::tests::UniqueTempPath("pu_delegation_closed_child");
  fs::create_directories(root / "reviewer" / ".pu");
  std::ofstream file(root / "reviewer" / ".pu" / "agents.json");
  file << R"({"name":"reviewer","model_binding":{"product": "ollama", "protocol": "ollama-native","model":"unused"}})";
  file.close();

  pu::Runtime parent;
  parent.SetWorkspaceRoot(root);

  pu::Delegation request;
  request.agent = "reviewer";
  request.prompt = "hello";
  const pu::DelegationResult result = parent.Delegate(request);

  REQUIRE(Says(result.error, "does not accept delegation"));
  REQUIRE(Says(result.error, "delegation: closed"));

  fs::remove_all(root);
}

TEST_CASE("a workspace that accepts delegation is asked", "[delegation]") {
  const fs::path root = pu::tests::UniqueTempPath("pu_delegation_open_child");
  fs::create_directories(root / "reviewer" / ".pu");
  std::ofstream file(root / "reviewer" / ".pu" / "agents.json");
  file << R"({"name":"reviewer","delegation":"open","model_binding":{"product": "ollama", "protocol": "ollama-native","model":"unused","address":"no-scheme"}})";
  file.close();

  pu::Runtime parent;
  parent.SetWorkspaceRoot(root);

  pu::Delegation request;
  request.agent = "reviewer";
  request.prompt = "hello";
  const pu::DelegationResult result = parent.Delegate(request);

  // The gate is open: what fails is the unreachable endpoint, not the child's refusal.
  REQUIRE_FALSE(Says(result.error, "does not accept delegation"));
  REQUIRE(result.agent == "reviewer");
  REQUIRE(result.model == "unused");

  fs::remove_all(root);
}

TEST_CASE("a named delegate refuses a path", "[delegation]") {
  pu::Runtime parent;
  parent.SetWorkspaceRoot(pu::tests::UniqueTempPath("pu_delegation_named_path"));

  pu::Delegation request;
  request.agent = "../outside";
  request.prompt = "hello";
  const pu::DelegationResult result = parent.Delegate(request);

  REQUIRE(Says(result.error, "child directory name, not a path"));
}

TEST_CASE("a delegate outside this workspace is asked at its own path", "[delegation]") {
  const fs::path workspace = pu::tests::UniqueTempPath("pu_delegation_parent");
  const fs::path elsewhere = pu::tests::UniqueTempPath("pu_delegation_elsewhere");
  fs::create_directories(workspace);
  fs::create_directories(elsewhere / ".pu");
  std::ofstream file(elsewhere / ".pu" / "agents.json");
  file << R"({"name":"helper","delegation":"open","model_binding":{"product":"ollama","protocol":"ollama-native","model":"unused","address":"no-scheme"}})";
  file.close();

  pu::Runtime parent;
  parent.SetWorkspaceRoot(workspace);

  pu::Delegation request;
  request.dir = elsewhere;
  request.prompt = "hello";
  const pu::DelegationResult result = parent.Delegate(request);

  // The gate is open: what fails is the unreachable endpoint, not the child's refusal.
  REQUIRE_FALSE(Says(result.error, "does not accept delegation"));
  REQUIRE(result.agent == "helper");
  REQUIRE(result.model == "unused");

  fs::remove_all(workspace);
  fs::remove_all(elsewhere);
}

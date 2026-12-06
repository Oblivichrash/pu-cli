// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>

#include "pu/agent_tools/delegation.hpp"
#include "pu/runtime/runtime.hpp"
#include "tests/mocks/test_helpers.hpp"

namespace {

namespace fs = std::filesystem;

bool Says(const std::string& text, const std::string& words) {
  return text.find(words) != std::string::npos;
}

}  // namespace

TEST_CASE("a delegated directory needs agents.json, not the old agents directory", "[delegation]") {
  const fs::path root = pu::tests::UniqueTempPath("pu_delegation_legacy_agents");
  fs::create_directories(root / ".pu" / "agents");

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
  file << R"({"name":"other","endpoint":{"vendor": "ollama", "protocol": "ollama-native","model":"unused"}})";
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

TEST_CASE("a named delegate refuses a path", "[delegation]") {
  pu::Runtime parent;
  parent.SetWorkspaceRoot(pu::tests::UniqueTempPath("pu_delegation_named_path"));

  pu::Delegation request;
  request.agent = "../outside";
  request.prompt = "hello";
  const pu::DelegationResult result = parent.Delegate(request);

  REQUIRE(Says(result.error, "child directory name, not a path"));
}

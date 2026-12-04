// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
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

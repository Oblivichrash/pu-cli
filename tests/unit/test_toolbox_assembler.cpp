// SPDX-License-Identifier: GPL-3.0-only
#include "app/toolbox_assembler.hpp"
#include "app/runtime_assembler.hpp"
#include "pu/runtime/runtime.hpp"
#include "tests/mocks/test_helpers.hpp"
#include "tools/paging.hpp"
#include "tools/toolbox.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

namespace {

namespace app = pu::app;
namespace fs = std::filesystem;
using pu::Runtime;
using pu::Toolbox;
using pu::config::AgentEntry;
using pu::runtime::ToolboxContext;

class TestToolboxContext : public ToolboxContext {
 public:
  explicit TestToolboxContext(fs::path workspace, bool delegated = false)
      : workspace_(std::move(workspace)), delegated_(delegated) {}

  pu::tools::Pager& Pager() override { return pager_; }
  fs::path WorkspaceRoot() const override { return workspace_; }
  bool IsDelegated() const override { return delegated_; }
  pu::CancellationToken TurnCancel() override {
    return pu::CancellationToken::None();
  }
  std::shared_ptr<pu::http::HttpClient> SharedHttp() override {
    return nullptr;
  }

 private:
  fs::path workspace_;
  bool delegated_;
  pu::tools::Pager pager_;
};

AgentEntry MinimalAgent() {
  AgentEntry agent;
  agent.name = "chat";
  agent.tools = {"bash", "read_file", "edit", "ask_dir"};
  agent.web_search.address = "http://127.0.0.1:1";
  return agent;
}

}  // namespace

TEST_CASE("Built-in registration follows the agent's tool list and budgets",
          "[app][toolbox]") {
  const pu::tests::ScopedTempDir root("pu_toolbox_assembler");
  AgentEntry agent = MinimalAgent();
  agent.paging.page_bytes = 1234;
  agent.payloads.retain_payload_bytes = 4321;

  Toolbox box;
  TestToolboxContext ctx(root.Path());
  app::RegisterBuiltinTools(box, ctx, agent);

  const auto names = box.ToolNames();
  REQUIRE(names.size() == 4);
  REQUIRE(std::find(names.begin(), names.end(), "execute_bash") != names.end());
  REQUIRE(std::find(names.begin(), names.end(), "read_file") != names.end());
  REQUIRE(std::find(names.begin(), names.end(), "edit") != names.end());
  REQUIRE(std::find(names.begin(), names.end(), "ask_dir") != names.end());
  REQUIRE(ctx.Pager().budget().page_bytes == 1234);
  REQUIRE(ctx.Pager().payload_budget().retain_payload_bytes == 4321);
}

TEST_CASE("Delegated agents do not register ask_dir", "[app][toolbox]") {
  const pu::tests::ScopedTempDir root("pu_toolbox_assembler_delegated");
  Toolbox box;
  TestToolboxContext ctx(root.Path(), /*delegated=*/true);
  app::RegisterBuiltinTools(box, ctx, MinimalAgent());

  const auto names = box.ToolNames();
  REQUIRE_FALSE(std::find(names.begin(), names.end(), "ask_dir") != names.end());
  REQUIRE(names.size() == 3);
}

TEST_CASE("Tool definition tokens use the same built-in registration path",
          "[app][toolbox]") {
  const pu::tests::ScopedTempDir root("pu_toolbox_assembler_tokens");
  AgentEntry agent = MinimalAgent();
  agent.tools = {"bash"};

  Toolbox box;
  TestToolboxContext ctx(root.Path());
  app::RegisterBuiltinTools(box, ctx, agent);
  REQUIRE(box.ToolNames().size() == 1);

  // Only bash is registered, so its definition is smaller than the full set.
  REQUIRE(app::BuiltinToolDefinitionTokens(agent, root.Path()) > 0);
  REQUIRE(app::BuiltinToolDefinitionTokens(MinimalAgent(), root.Path()) >
          app::BuiltinToolDefinitionTokens(agent, root.Path()));
}

TEST_CASE("BuildRuntime stays alive while its assembled CommandRouter routes commands",
          "[app][runtime]") {
  const pu::tests::ScopedTempDir root("pu_build_runtime_ownership");
  fs::create_directories(root.Path() / ".pu");
  {
    std::ofstream out(root.Path() / ".pu" / "agents.json", std::ios::trunc);
    out << R"({"name":"chat","description":"Default agent","model_binding":{
      "product":"ollama","protocol":"ollama-native",
      "address":"http://127.0.0.1:11434","model":"chat-model",
      "context_window":8192}})";
  }

  const pu::tests::ScopedEnvVar home("PU_HOME", root.Path().string());
  const pu::tests::ScopedWorkingDir cwd(root.Path());
  auto runtime = app::BuildRuntime(Runtime::Options{});
  runtime->Initialize();

  const pu::ExecutionResult reply = runtime->ProcessInput(
      "/help", pu::CancellationToken::None(), nullptr,
      pu::CancellationToken::None(), {}, /*as_command=*/true);
  REQUIRE(reply.was_command);
  REQUIRE_FALSE(reply.has_error);
  REQUIRE(reply.content.find("/help") != std::string::npos);
  runtime->Shutdown();
}

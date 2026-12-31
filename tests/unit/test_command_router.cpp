// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/io_context.hpp>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>

#include "app/runtime_assembler.hpp"
#include "pu/config/agent_manager.hpp"
#include "pu/config/agents.hpp"
#include "pu/core/http_client.hpp"
#include "pu/products/product.hpp"
#include "pu/products/reasoning.hpp"
#include "pu/runtime/command_context.hpp"
#include "pu/runtime/command_router.hpp"
#include "pu/runtime/runtime.hpp"
#include "pu/session/session.hpp"
#include "tests/mocks/test_helpers.hpp"

using namespace pu;

namespace {

struct RouterFixture {
  pu::tests::ScopedTempDir root{"pu_command_router_test_"};
  std::unique_ptr<pu::tests::ScopedEnvVar> home;
  std::unique_ptr<pu::tests::ScopedWorkingDir> cwd;

  std::unique_ptr<Runtime> runtime;
  std::unique_ptr<CommandRouter> router;

  RouterFixture() {
    std::filesystem::create_directories(root.Path() / ".pu");
    WriteAgentsFile();

    home = std::make_unique<pu::tests::ScopedEnvVar>("PU_HOME", root.Path().string());
    cwd = std::make_unique<pu::tests::ScopedWorkingDir>(root.Path());

    runtime = app::BuildRuntime(Runtime::Options{});
    runtime->Initialize();
    router = std::make_unique<CommandRouter>(*runtime);
  }

  ~RouterFixture() {
    if (router) router.reset();
    if (runtime) runtime->Shutdown();
  }

  CommandReply Route(const std::string& input) {
    return router->Route(input, *runtime->DefaultSession());
  }

 private:
  void WriteAgentsFile() const {
    boost::json::value cfg = {
        {"name", "chat"},
        {"description", "Default agent"},
        {"model_binding",
         {{"product", "ollama"},
                      {"protocol", "ollama-native"},
          {"address", "http://127.0.0.1:11434"},
          {"model", "chat-model"},
        {"context_window", 8192}}},
    };
    std::ofstream out(root.Path() / ".pu" / "agents.json", std::ios::trunc);
    out << boost::json::serialize(cfg);
  }
};

}  // namespace

TEST_CASE("CommandRouter dispatches registered commands through the registry", "[router]") {
  RouterFixture f;
  CommandReply reply;
  std::string output;

  reply = f.Route("/help");
  REQUIRE(reply.ok);
  output = reply.text;
  REQUIRE(output.find("/help") != std::string::npos);
  REQUIRE(output.find("/model-binding") != std::string::npos);
  REQUIRE(output.find("/exit, /quit") != std::string::npos);

  reply = f.Route("/clear");
  REQUIRE(reply.ok);
  output = reply.text;
  REQUIRE(output == "Conversation history cleared.");

  reply = f.Route("/agents");
  REQUIRE(reply.ok);
  output = reply.text;
  REQUIRE(output.find("chat") != std::string::npos);
}

TEST_CASE("CommandRouter routes through the instance that was built last", "[router]") {
  {
    RouterFixture first;
    CommandReply reply;
    std::string output;
    reply = first.Route("/help");
    REQUIRE(reply.ok);
    output = reply.text;
    REQUIRE(output.find("/help") != std::string::npos);
  }

  RouterFixture second;
  CommandReply reply;
  std::string output;
  reply = second.Route("/help");
  REQUIRE(reply.ok);
  output = reply.text;
  REQUIRE(output.find("/help") != std::string::npos);
  reply = second.Route("/agents");
  REQUIRE(reply.ok);
  output = reply.text;
  REQUIRE(output.find("chat") != std::string::npos);
}

TEST_CASE("CommandRouter handles /exit and /quit outside the registry", "[router]") {
  RouterFixture f;

  for (const char* leaving : {"/exit", "/quit"}) {
    const CommandReply reply = f.Route(leaving);
    REQUIRE(reply.routed);
    REQUIRE(reply.ok);
    REQUIRE(reply.text.empty());
  }
}

TEST_CASE("CommandRouter distinguishes a failed command from a line that is not one",
          "[router]") {
  RouterFixture f;

  for (const char* unknown : {"/definitely-not-a-command", "/unknown",
                              "/unknown add remember this", "/unknown show"}) {
    const CommandReply reply = f.Route(unknown);
    REQUIRE(reply.routed);
    REQUIRE_FALSE(reply.ok);
    REQUIRE(reply.text.find("Unknown command") != std::string::npos);
  }

  for (const char* message : {"just a message", "", "   "}) {
    const CommandReply reply = f.Route(message);
    REQUIRE_FALSE(reply.routed);
    REQUIRE(reply.text.empty());
  }
}

TEST_CASE("CommandRouter gives /model-binding the address its type implies", "[router]") {
  RouterFixture f;
  CommandReply reply;
  std::string output;

  reply = f.Route("/model-binding workbuddy deepseek-v4-flash");
  REQUIRE(reply.ok);
  output = reply.text;
  REQUIRE(output.find(products::DefaultAddressFor(products::ProductId::kWorkBuddy)) != std::string::npos);

  reply = f.Route("/model-binding ollama llama3");
  REQUIRE(reply.ok);
  output = reply.text;
  REQUIRE(output.find("http://localhost:11434") != std::string::npos);

  reply = f.Route("/model-binding gpt whatever");
  REQUIRE(reply.routed);
  REQUIRE_FALSE(reply.ok);
  output = reply.text;
  REQUIRE(output.find("Unknown type") != std::string::npos);
}

TEST_CASE("CommandRouter will not take a key at the prompt", "[router]") {
  RouterFixture f;
  CommandReply reply;
  std::string output;

  reply = f.Route("/model-binding ollama llama3 http://localhost:11434 sk-secret");
  REQUIRE(reply.routed);
  REQUIRE_FALSE(reply.ok);
  output = reply.text;
  REQUIRE(output.find("agents.json") != std::string::npos);
  REQUIRE(output.find("sk-secret") == std::string::npos);

  reply = f.Route("/model-binding");
  REQUIRE(reply.ok);
  output = reply.text;
  REQUIRE(output.find("chat-model") != std::string::npos);

  reply = f.Route("/model-binding ollama llama3 http://localhost:11500");
  REQUIRE(reply.ok);
  output = reply.text;
  REQUIRE(output.find("Switched model binding to") != std::string::npos);
  REQUIRE(output.find("http://localhost:11500") != std::string::npos);
}

TEST_CASE("CommandRouter reports one current state for /model-binding and /agents", "[router]") {
  RouterFixture f;
  CommandReply reply;
  std::string output;

  reply = f.Route("/agents");
  REQUIRE(reply.ok);
  output = reply.text;
  REQUIRE(output.find("chat") != std::string::npos);
  REQUIRE(output.find("chat-model") != std::string::npos);

  reply = f.Route("/model-binding workbuddy deepseek-v4-flash");
  REQUIRE(reply.ok);
  output = reply.text;
  REQUIRE(output.find("workbuddy") != std::string::npos);

  reply = f.Route("/agents");
  REQUIRE(reply.ok);
  output = reply.text;
  REQUIRE(output.find("chat") != std::string::npos);
  REQUIRE(output.find("workbuddy") != std::string::npos);
  REQUIRE(output.find("deepseek-v4-flash") != std::string::npos);

  reply = f.Route("/model-binding");
  REQUIRE(reply.ok);
  const std::string current = reply.text;
  REQUIRE(current.find("workbuddy") != std::string::npos);
  REQUIRE(current.find("deepseek-v4-flash") != std::string::npos);
}

TEST_CASE("An endpoint switch keeps the agent and its name", "[router]") {
  RouterFixture f;
  CommandReply reply;
  std::string output;

  reply = f.Route("/model-binding ollama llama3");
  REQUIRE(reply.ok);
  output = reply.text;
  REQUIRE(output.find("Switched model binding to") != std::string::npos);

  reply = f.Route("/model-binding");
  REQUIRE(reply.ok);
  output = reply.text;
  REQUIRE(output.find("ollama") != std::string::npos);
  REQUIRE(output.find("llama3") != std::string::npos);

  reply = f.Route("/agents");
  REQUIRE(reply.ok);
  output = reply.text;
  REQUIRE(output.find("chat") != std::string::npos);
  REQUIRE(output.find("ollama") != std::string::npos);
}

// Mock ICommandContext: CommandRouter should depend only on this narrow interface, not Runtime.

class MockHttpClient : public pu::http::HttpClient {
 public:
  pu::http::Response Get(const std::string&,
                         const std::vector<std::string>&) override {
    return {200, "{}"};
  }

  boost::asio::awaitable<pu::http::Response> GetAsync(
      const std::string&, const std::vector<std::string>&,
      boost::asio::io_context&,
      pu::CancellationToken = {}) override {
    co_return pu::http::Response{200, "{}"};
  }

  boost::asio::awaitable<unsigned> StreamRequestAsync(
      pu::http::HttpMethod, const std::string&, const std::string&,
      const std::vector<std::string>&,
      std::function<size_t(char*, size_t)>,
      boost::asio::io_context&,
      pu::CancellationToken,
      std::function<void(const std::string&, const std::string&)>) override {
    co_return 200u;
  }
};

class MockCommandContext : public pu::ICommandContext {
 public:
  MockCommandContext() {
    current_binding_.product = products::ProductId::kOllama;
    current_binding_.protocol = products::Protocol::kOllamaNative;
    current_binding_.address = "http://127.0.0.1:11434";
    current_binding_.model = "mock-model";
  }

  pu::AgentManager& Agents() override { return agent_manager_; }

  products::ModelBinding CurrentModelBinding() const override {
    return current_binding_;
  }

  const config::AgentEntry* AgentConfig(const std::string& name) const override {
    return agent_manager_.AgentConfig(name);
  }

  void SwitchAgent(const config::AgentEntry& agent) override {
    switched_agent = agent.name;
    agent_manager_.SetActiveAgent(agent.name);
  }

  void SwitchModelBinding(const products::ModelBinding& endpoint) override {
    switched_binding = endpoint;
    current_binding_ = endpoint;
  }

  pu::http::HttpClient& Http() override { return http_client_; }

  std::optional<products::ReasoningEffort> CurrentReasoningEffort() const override {
    return current_effort_;
  }

  std::optional<int> CurrentReasoningBudget() const override {
    return current_budget_;
  }

  std::optional<products::ReasoningEffort> ReasoningEffortOverride() const override {
    return effort_override_;
  }

  std::optional<int> ReasoningBudgetOverride() const override {
    return budget_override_;
  }

  void SetReasoningEffort(std::optional<products::ReasoningEffort> effort) override {
    effort_set = effort;
    current_effort_ = effort;
  }

  void SetReasoningBudget(std::optional<int> budget_tokens) override {
    budget_set = budget_tokens;
    current_budget_ = budget_tokens;
  }

  // call records that can be asserted
  std::string switched_agent;
  products::ModelBinding switched_binding;
  std::optional<products::ReasoningEffort> effort_set;
  std::optional<int> budget_set;

  void LoadAgentConfigs(const std::vector<config::AgentEntry>& configs) {
    agent_manager_.LoadAgentConfigs(configs);
  }

 private:
  pu::AgentManager agent_manager_;
  MockHttpClient http_client_;
  products::ModelBinding current_binding_;
  std::optional<products::ReasoningEffort> current_effort_;
  std::optional<int> current_budget_;
  std::optional<products::ReasoningEffort> effort_override_;
  std::optional<int> budget_override_;
};

namespace {

CommandReply RouteViaMock(const std::string& input,
                          MockCommandContext& ctx,
                          pu::Session& session) {
  pu::CommandRouter router(ctx);
  return router.Route(input, session);
}

}  // namespace

TEST_CASE("CommandRouter works with a MockCommandContext, not a real Runtime",
          "[router][unit]") {
  MockCommandContext ctx;
  pu::Session session;

  // /model-binding with no args: report current binding
  auto reply = RouteViaMock("/model-binding", ctx, session);
  REQUIRE(reply.ok);
  REQUIRE(reply.text.find("ollama") != std::string::npos);
  REQUIRE(reply.text.find("mock-model") != std::string::npos);

  // /model-binding <type> <model>: call SwitchModelBinding
  reply = RouteViaMock("/model-binding openai gpt-4", ctx, session);
  REQUIRE(reply.ok);
  REQUIRE(ctx.switched_binding.model == "gpt-4");
  REQUIRE(ctx.switched_binding.product == products::ProductId::kOpenAI);

  // /agents: call Agents()
  reply = RouteViaMock("/agents", ctx, session);
  REQUIRE(reply.ok);

  // /reasoning <effort>: call SetReasoningEffort
  reply = RouteViaMock("/reasoning high", ctx, session);
  REQUIRE(reply.ok);
  REQUIRE(ctx.effort_set.has_value());
  REQUIRE(*ctx.effort_set == products::ReasoningEffort::kHigh);

  // /reasoning budget <n>: call SetReasoningBudget
  reply = RouteViaMock("/reasoning budget 256", ctx, session);
  REQUIRE(reply.ok);
  REQUIRE(ctx.budget_set.has_value());
  REQUIRE(*ctx.budget_set == 256);

  // unknown command: fail
  reply = RouteViaMock("/no-such-command", ctx, session);
  REQUIRE(reply.routed);
  REQUIRE_FALSE(reply.ok);
  REQUIRE(reply.text.find("Unknown command") != std::string::npos);
}

TEST_CASE("CommandRouter /model-binding switch records the target binding",
          "[router][unit]") {
  MockCommandContext ctx;
  pu::Session session;

  auto reply = RouteViaMock("/model-binding deepseek deepseek-chat", ctx, session);
  REQUIRE(reply.ok);
  REQUIRE(ctx.switched_binding.product == products::ProductId::kDeepSeek);
  REQUIRE(ctx.switched_binding.model == "deepseek-chat");
  REQUIRE(ctx.switched_agent.empty());  // no agent switched
}

TEST_CASE("CommandRouter /model-binding <agent> switches the agent",
          "[router][unit]") {
  // pre-register an agent
  MockCommandContext ctx;
  pu::config::AgentEntry e;
  e.name = "child";
  e.model_binding.product = products::ProductId::kOllama;
  e.model_binding.protocol = products::Protocol::kOllamaNative;
  e.model_binding.address = "http://127.0.0.1:11434";
  e.model_binding.model = "child-model";
  ctx.LoadAgentConfigs({e});

  pu::Session session;
  auto reply = RouteViaMock("/model-binding child", ctx, session);
  REQUIRE(reply.ok);
  REQUIRE(ctx.switched_agent == "child");
}

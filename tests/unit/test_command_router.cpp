// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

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

  Runtime runtime;
  std::unique_ptr<CommandRouter> router;

  RouterFixture() {
    std::filesystem::create_directories(root.Path() / ".pu");
    WriteAgentsFile();

    home = std::make_unique<pu::tests::ScopedEnvVar>("PU_HOME", root.Path().string());
    cwd = std::make_unique<pu::tests::ScopedWorkingDir>(root.Path());

    runtime.Initialize();
    router = std::make_unique<CommandRouter>(runtime);
  }

  ~RouterFixture() {
    if (router) router.reset();
    runtime.Shutdown();
  }

  CommandReply Route(const std::string& input) {
    return router->Route(input, *runtime.DefaultSession());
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

// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "pu/app/cli.hpp"
#include "pu/config/agents.hpp"
#include "pu/core/logging.hpp"
#include "pu/llm/protocol_spec.hpp"
#include "pu/runtime/runtime.hpp"
#include "pu/session/session.hpp"
#include "tests/mocks/test_helpers.hpp"

namespace fs = std::filesystem;
using namespace pu;
using namespace pu::tests;

namespace {

class BackendSourceFixture {
 public:
  BackendSourceFixture() {
    root_ = UniqueTempPath("pu_backend_source");
    std::error_code ec;
    fs::remove_all(root_, ec);
    fs::create_directories(root_ / ".pu");
    Write(0.3f);
  }

  ~BackendSourceFixture() {
    // A `Runtime` built against this directory starts its log file inside it, and the async
    // writer is not bound to the runtime's lifetime: the workspace root is process-wide, so it
    // keeps naming this directory after every runtime here is gone. Removing the directory while
    // the writer still points at it leaves the next flush to recreate `.pu/logs` in a path meant
    // to be empty, which is one stranded directory per run. Clearing the root first puts the
    // writer back on the process's own directory.
    pu::SetWorkspaceRoot({});
    std::error_code ec;
    fs::remove_all(root_, ec);
  }

  const fs::path& root() const { return root_; }

  void Write(float temperature) {
    boost::json::value cfg = {
        {"name", "chat"},
        {"backend",
         {
             {"gateway", "openai"},
             {"host", "http://127.0.0.1:1"},
             {"model", "test-model"},
             {"temperature", temperature},
             {"thinking", "none"},
         }},
    };
    std::ofstream out(root_ / ".pu" / "agents.json", std::ios::trunc);
    out << boost::json::serialize(cfg);
  }

 private:
  fs::path root_;
};

}  // namespace

TEST_CASE("A backend keeps a thinking level through a round trip", "[backend]") {
  model::Backend cfg;
  cfg.gateway = model::GatewayId::kOpenAI;
  cfg.host = "http://127.0.0.1:1";
  cfg.model = "test-model";
  cfg.thinking = ThinkingLevel::kHigh;

  const model::Backend read =
      boost::json::value_to<model::Backend>(boost::json::value_from(cfg));

  REQUIRE(read.thinking == ThinkingLevel::kHigh);
  REQUIRE(read.model == "test-model");
}

TEST_CASE("A backend keeps its type through a round trip", "[backend]") {
  for (const model::GatewayId type : {model::GatewayId::kOllama, model::GatewayId::kOpenAI,
                                         model::GatewayId::kTencent}) {
    model::Backend cfg;
    cfg.gateway = type;
    cfg.host = "https://example.invalid/v1";
    cfg.model = "test-model";

    const model::Backend read =
        boost::json::value_to<model::Backend>(boost::json::value_from(cfg));

    REQUIRE(read.gateway == type);
  }
}

TEST_CASE("A stored backend naming a gateway this build has not got is refused", "[backend]") {
  const boost::json::value stored = {
      {"gateway", "some-gateway"}, {"host", "https://example.invalid/v1"}, {"model", "test-model"}};

  REQUIRE_THROWS_AS(boost::json::value_to<model::Backend>(stored), pu::GenericError);
}

TEST_CASE("A stored backend naming no gateway is refused rather than defaulted", "[backend]") {
  // The field was named `type` before the gateway table; a file still carrying it names no
  // gateway, and reading it as ollama would send its turns to a host nobody chose.
  for (const boost::json::value& stored :
       {boost::json::value{{"host", "https://example.invalid/v1"}, {"model", "test-model"}},
        boost::json::value{{"type", "openai"}, {"host", "https://example.invalid/v1"},
                           {"model", "test-model"}},
        boost::json::value{{"gateway", ""}, {"model", "test-model"}}}) {
    REQUIRE_THROWS_AS(boost::json::value_to<model::Backend>(stored), pu::GenericError);
  }
}

TEST_CASE("A type is named the same way in configuration and in an answer", "[backend]") {
  REQUIRE(model::ParseGatewayId("tencent") == model::GatewayId::kTencent);
  REQUIRE(model::ParseGatewayId("openai") == model::GatewayId::kOpenAI);
  REQUIRE(model::ParseGatewayId("ollama") == model::GatewayId::kOllama);
  REQUIRE(model::ParseGatewayId("anthropic") == model::GatewayId::kAnthropic);
  REQUIRE_FALSE(model::ParseGatewayId("gpt").has_value());

  REQUIRE(std::string(model::GatewayName(model::GatewayId::kTencent)) == "tencent");
  REQUIRE(std::string(model::GatewayName(model::GatewayId::kAnthropic)) == "anthropic");
}

TEST_CASE("A session spec carries only the agent and the thinking override", "[backend]") {
  SessionSpec chosen;
  chosen.agent_name = "chat";

  const boost::json::value written = chosen.Serialize();
  REQUIRE(written.as_object().count("agent_name") == 1);
  REQUIRE(written.as_object().count("thinking_override") == 0);

  chosen.overrides["thinking"] = boost::json::value("low");

  const auto restored = SessionSpec::Deserialize(chosen.Serialize());
  REQUIRE(restored.has_value());
  REQUIRE(restored->agent_name == "chat");
  REQUIRE(restored->overrides.at("thinking") == "low");
  REQUIRE(restored->ThinkingOverride() == ThinkingLevel::kLow);
}

TEST_CASE("Editing agents.json is enough to change the backend", "[backend]") {
  BackendSourceFixture fixture;

  {
    ScopedWorkingDir in_workspace(fixture.root());
    Runtime runtime;
    runtime.Initialize();
    REQUIRE(runtime.CurrentBackend().temperature == Catch::Approx(0.3f));
  }

  fixture.Write(0.9f);

  {
    ScopedWorkingDir in_workspace(fixture.root());
    Runtime runtime;
    runtime.Initialize();
    REQUIRE(runtime.CurrentBackend().temperature == Catch::Approx(0.9f));
  }
}

TEST_CASE("Switching the backend keeps the agent and the tooling", "[backend]") {
  BackendSourceFixture fixture;
  ScopedWorkingDir in_workspace(fixture.root());
  Runtime runtime;
  runtime.Initialize();

  REQUIRE(runtime.CurrentBackend().model == "test-model");
  const auto names_before = runtime.Agents().AgentNames();

  model::Backend replacement = runtime.CurrentBackend();
  replacement.model = "other-model";
  runtime.SwitchBackend(replacement);

  REQUIRE(runtime.CurrentBackend().model == "other-model");
  REQUIRE(runtime.DefaultSession() != nullptr);
  // One agent has one backend: the switch replaces the backend and nothing else, so the agent
  // keeps its name and no second agent is added to the list.
  REQUIRE(runtime.DefaultSession()->Spec().agent_name == "chat");
  REQUIRE(runtime.Agents().AgentNames() == names_before);
}

TEST_CASE("A session this build cannot read is kept, not overwritten", "[backend]") {
  BackendSourceFixture fixture;
  const fs::path session_path = fixture.root() / ".pu" / "session.json";
  const fs::path backup_path = fixture.root() / ".pu" / "session.json.bak";

  const std::string unreadable =
      R"({"schema_version": 6, "conversation": {"history": {}}, "session_spec": {"agent_name": "chat"}})";
  {
    std::ofstream out(session_path, std::ios::trunc);
    out << unreadable;
  }

  {
    ScopedWorkingDir in_workspace(fixture.root());
    Runtime runtime;
    runtime.Initialize();
    runtime.Shutdown();
  }

  std::ifstream backup(backup_path, std::ios::binary);
  REQUIRE(backup.is_open());
  const std::string kept((std::istreambuf_iterator<char>(backup)),
                         std::istreambuf_iterator<char>());
  REQUIRE(kept == unreadable);

  // The path no longer holds what could not be read: either the fresh conversation has
  // not been saved yet, or what stands there is that fresh conversation.
  const auto holds_unreadable = [&] {
    std::ifstream in(session_path, std::ios::binary);
    if (!in.is_open()) return false;
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return text == unreadable;
  }();
  REQUIRE_FALSE(holds_unreadable);
}

TEST_CASE("A gateway name is one product, and the table answers for all of them", "[backend]") {
  for (const char* name : {"ollama", "ollama-cloud", "openai", "deepseek", "nvidia", "tencent",
                          "anthropic", "llamacpp"}) {
    const std::optional<model::GatewayId> id = model::ParseGatewayId(name);
    REQUIRE(id.has_value());
    REQUIRE(std::string(model::GatewayName(*id)) == name);
    REQUIRE_FALSE(model::DefaultHostFor(*id).empty());
  }
}

TEST_CASE("A product names its routes, and only some have more than one", "[backend]") {
  for (const model::Gateway& gateway : model::Gateways()) {
    REQUIRE_FALSE(gateway.routes.empty());
    REQUIRE(model::CarriesProtocol(gateway.id, gateway.routes.front().protocol));
    for (const model::RouteSpec& variant : gateway.routes) {
      REQUIRE(model::CarriesProtocol(gateway.id, variant.protocol));
      REQUIRE_FALSE(variant.default_host.empty());
      REQUIRE_FALSE(variant.endpoint_path.empty());
      REQUIRE(std::string(model::ProtocolName(variant.protocol)) ==
              std::string(model::ProtocolNames()[
                  static_cast<size_t>(variant.protocol)]));
    }
    // Absent a protocol a backend takes the first route, so the two must agree.
    REQUIRE(model::DefaultHostFor(gateway.id) == gateway.routes.front().default_host);
  }
}

TEST_CASE("Three products answer two protocols, and each route keeps its own address", "[backend]") {
  REQUIRE(model::Gateways().size() == 8);
  REQUIRE(model::CarriesProtocol(model::GatewayId::kTencent, model::Protocol::kChatCompletions));
  REQUIRE(model::CarriesProtocol(model::GatewayId::kTencent, model::Protocol::kMessages));
  REQUIRE(model::DefaultHostFor(model::GatewayId::kTencent, model::Protocol::kChatCompletions) ==
          "https://copilot.tencent.com/v2");
  REQUIRE(model::DefaultHostFor(model::GatewayId::kTencent, model::Protocol::kMessages) ==
          "https://copilot.tencent.com/v1");
  REQUIRE(model::CarriesProtocol(model::GatewayId::kOpenAI, model::Protocol::kResponses));
  REQUIRE(model::CarriesProtocol(model::GatewayId::kNim, model::Protocol::kResponses));
  REQUIRE(model::DefaultHostFor(model::GatewayId::kNim, model::Protocol::kResponses) ==
          "https://integrate.api.nvidia.com/v1");
}

// A row says what is unusual about a product, not what the product is allowed to speak: a
// protocol the row never mentions is still reachable, and is assembled from the protocol table.
TEST_CASE("A route the row does not list is still a route", "[backend]") {
  REQUIRE_FALSE(model::CarriesProtocol(model::GatewayId::kOllama, model::Protocol::kMessages));
  const model::RouteSpec& derived =
      model::EffectiveRoute(model::GatewayId::kOllama, model::Protocol::kMessages);
  REQUIRE(derived.protocol == model::Protocol::kMessages);
  REQUIRE(derived.endpoint_path == "/messages");
  REQUIRE_FALSE(derived.default_host.empty());

  // A route the product stops declaring leaves the page's menu, and a file naming it still
  // derives: the protocol table, not the product, is what makes an unlisted route reachable.
  REQUIRE_FALSE(model::CarriesProtocol(model::GatewayId::kTencent, model::Protocol::kResponses));
  const model::RouteSpec& derived_responses =
      model::EffectiveRoute(model::GatewayId::kTencent, model::Protocol::kResponses);
  REQUIRE(derived_responses.protocol == model::Protocol::kResponses);
  REQUIRE(derived_responses.endpoint_path == "/responses");
}

TEST_CASE("Naming a gateway reaches it without an agents.json entry", "[backend]") {
  const model::Backend nim = model::BackendForGateway("nvidia");
  REQUIRE(nim.gateway == model::GatewayId::kNim);
  REQUIRE(nim.host == "https://integrate.api.nvidia.com/v1");

  // Two products on one protocol keep their own hosts, which is why the gateway names the
  // product and not the protocol format.
  REQUIRE(model::BackendForGateway("deepseek").host == "https://api.deepseek.com/v1");
  REQUIRE(model::BackendForGateway("openai").host == "https://api.openai.com/v1");
}

TEST_CASE("Naming a gateway this build has not got says which it has", "[backend]") {
  try {
    (void)model::BackendForGateway("frobnicate");
    FAIL("a gateway this build has not got was accepted");
  } catch (const pu::GenericError& e) {
    const std::string message = e.what();
    REQUIRE(message.find("Unknown gateway") != std::string::npos);
    // The candidates, since a name typed from memory is the case this guards.
    REQUIRE(message.find("nvidia") != std::string::npos);
    REQUIRE(message.find("tencent") != std::string::npos);
  }
}

TEST_CASE("A read-only command reads the session's backend until a gateway is named",
          "[backend]") {
  BackendSourceFixture fixture;
  ScopedWorkingDir in_workspace(fixture.root());
  Runtime runtime;
  runtime.Initialize();

  // No gateway, no model: the session's own backend, which is what `pu models` and
  // `pu probe` read when a caller names neither.
  const model::Backend inherited = cli::ReadOnlyBackend("", "", runtime);
  REQUIRE(inherited.gateway == runtime.CurrentBackend().gateway);

  // A named gateway is built from the table and never adopted.
  const model::Backend before = runtime.CurrentBackend();
  const model::Backend named = cli::ReadOnlyBackend("nvidia", "", runtime);
  REQUIRE(named.gateway == model::GatewayId::kNim);
  REQUIRE(runtime.CurrentBackend().gateway == before.gateway);
  REQUIRE(runtime.CurrentBackend().model == before.model);

  // `--model` is honoured in both branches. It used to be read only when a gateway
  // was named, so `pu probe --model X` silently kept the agent's model.
  REQUIRE(cli::ReadOnlyBackend("", "chosen", runtime).model == "chosen");
  REQUIRE(cli::ReadOnlyBackend("nvidia", "chosen", runtime).model == "chosen");
}

TEST_CASE("Every protocol declares what it can carry", "[backend][protocol]") {
  const std::span<const pu::llm::ProtocolSpec> specs = pu::llm::ProtocolSpecs();
  REQUIRE(specs.size() == static_cast<std::size_t>(model::kProtocolCount));

  for (const auto& spec : specs) {
    CHECK(spec.name.size() != 0);
    CHECK(spec.capabilities.streaming);
    CHECK(spec.capabilities.tool_calls);
    CHECK(spec.capabilities.usage);
  }

  const auto& responses = pu::llm::ResponsesSpec();
  CHECK(responses.capabilities.structured_output);
  CHECK(responses.capabilities.server_state);

  const auto& messages = pu::llm::MessagesSpec();
  CHECK(messages.capabilities.file_input);

  const auto& chat = pu::llm::ChatCompletionsSpec();
  CHECK_FALSE(chat.capabilities.server_state);
}

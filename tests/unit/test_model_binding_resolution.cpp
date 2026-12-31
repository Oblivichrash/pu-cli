// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_approx.hpp>
#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "app/runtime_assembler.hpp"
#include "cli/cli.hpp"
#include "pu/config/agents.hpp"
#include "pu/core/logging.hpp"
#include "pu/llm/protocol_spec.hpp"
#include "pu/config/agent_manager.hpp"
#include "pu/runtime/runtime.hpp"
#include "pu/session/session.hpp"
#include "tests/mocks/test_helpers.hpp"

namespace fs = std::filesystem;
using namespace pu;
using namespace pu::tests;

namespace {

class EndpointSourceFixture {
 public:
  EndpointSourceFixture() {
    root_ = UniqueTempPath("pu_endpoint_source");
    std::error_code ec;
    fs::remove_all(root_, ec);
    fs::create_directories(root_ / ".pu");
    Write(0.3f);
  }

  ~EndpointSourceFixture() {
    pu::SetWorkspaceRoot({});
    std::error_code ec;
    fs::remove_all(root_, ec);
  }

  const fs::path& root() const { return root_; }

  void Write(float temperature) {
    boost::json::value cfg = {
        {"name", "chat"},
        {"model_binding",
         {
             {"product", "openai"},
                      {"protocol", "chat-completions"},
             {"address", "http://127.0.0.1:1"},
             {"model", "test-model"},
             {"temperature", temperature},
             {"context_window", 8192},
             {"reasoning_effort", "off"},
         }},
    };
    std::ofstream out(root_ / ".pu" / "agents.json", std::ios::trunc);
    out << boost::json::serialize(cfg);
  }

 private:
  fs::path root_;
};

}  // namespace

TEST_CASE("A model binding keeps a reasoning effort through a round trip", "[model-binding]") {
  products::ModelBinding cfg;
  cfg.product = products::ProductId::kDeepSeek;
  cfg.protocol = products::Protocol::kChatCompletions;
  cfg.address = "http://127.0.0.1:1";
  cfg.model = "test-model";
  cfg.context_window = 8192;
  cfg.reasoning.effort = products::ReasoningEffort::kHigh;

  const products::ModelBinding read =
      boost::json::value_to<products::ModelBinding>(boost::json::value_from(cfg));

  REQUIRE(read.reasoning.effort == products::ReasoningEffort::kHigh);
  REQUIRE(read.model == "test-model");
}

TEST_CASE("A key the route does not name is refused when the model binding is read",
          "[model-binding]") {
  boost::json::value raw = {
      {"product", "anthropic"},
      {"protocol", "messages"},
      {"address", "http://127.0.0.1:1"},
      {"model", "test-model"},
      {"context_window", 8192},
      {"reasoning_effort", "high"},
  };

  const auto refusal = [](const boost::json::value& endpoint) {
    try {
      boost::json::value_to<products::ModelBinding>(endpoint);
    } catch (const std::system_error& e) {
      return std::string(e.what());
    }
    return std::string();
  };

  REQUIRE(refusal(raw).starts_with(
      "'reasoning_effort' does not belong to anthropic messages"));

  raw = {
      {"product", "deepseek"},
      {"protocol", "chat-completions"},
      {"address", "http://127.0.0.1:1"},
      {"model", "test-model"},
      {"context_window", 8192},
      {"reasoning_budget", 4096},
  };

  REQUIRE(refusal(raw).starts_with(
      "'reasoning_budget' does not belong to deepseek chat-completions"));
}

TEST_CASE("A reasoning effort uses the canonical vocabulary", "[model-binding]") {
  // The file names a canonical effort. The product adapter maps it to the route's
  // native vocabulary after the model's catalogue says which efforts it supports.
  boost::json::value raw = {
      {"product", "openai"},
      {"protocol", "chat-completions"},
      {"address", "http://127.0.0.1:1"},
      {"model", "test-model"},
      {"context_window", 8192},
      {"reasoning_effort", "ultra"},
  };

  REQUIRE(boost::json::value_to<products::ModelBinding>(raw).reasoning.effort == products::ReasoningEffort::kUltra);

  raw.as_object()["reasoning_effort"] = "made-up-word";
  REQUIRE_THROWS_AS(boost::json::value_to<products::ModelBinding>(raw), std::system_error);
}

TEST_CASE("A product owns its reported billing", "[model-binding][usage]") {
  const products::Product& workbuddy = products::ProductForId(products::ProductId::kWorkBuddy);
  REQUIRE(workbuddy.billing.kind == products::BillingKind::kReported);
  REQUIRE(workbuddy.billing.field == "credit");
  REQUIRE(workbuddy.billing.unit == "credits");

  const products::Product& openai = products::ProductForId(products::ProductId::kOpenAI);
  REQUIRE(openai.billing.kind == products::BillingKind::kNone);
}

TEST_CASE("A model binding keeps its type through a round trip", "[model-binding]") {
  for (const products::ProductId type : {products::ProductId::kOllama, products::ProductId::kOpenAI,
                                         products::ProductId::kWorkBuddy}) {
    products::ModelBinding cfg;
    cfg.product = type;
    cfg.protocol = products::Protocol::kChatCompletions;
    cfg.context_window = 8192;
    cfg.address = "https://example.invalid/v1";
    cfg.model = "test-model";

    const products::ModelBinding read =
        boost::json::value_to<products::ModelBinding>(boost::json::value_from(cfg));

    REQUIRE(read.product == type);
  }
}

TEST_CASE("A stored endpoint naming a product this build has not got is refused", "[model-binding]") {
  const boost::json::value stored = {
      {"product", "some-product"}, {"address", "https://example.invalid/v1"}, {"model", "test-model"}};

  REQUIRE_THROWS_AS(boost::json::value_to<products::ModelBinding>(stored), std::system_error);
}

TEST_CASE("A stored endpoint naming no product is refused rather than defaulted", "[model-binding]") {
  for (const boost::json::value& stored :
       {boost::json::value{{"address", "https://example.invalid/v1"}, {"model", "test-model"}},
        boost::json::value{{"type", "openai"}, {"address", "https://example.invalid/v1"},
                           {"model", "test-model"}},
        boost::json::value{{"product", ""}, {"model", "test-model"}}}) {
    REQUIRE_THROWS_AS(boost::json::value_to<products::ModelBinding>(stored), std::system_error);
  }
}

TEST_CASE("A type is named the same way in configuration and in an answer", "[model-binding]") {
  REQUIRE(products::ParseProductId("workbuddy") == products::ProductId::kWorkBuddy);
  REQUIRE(products::ParseProductId("openai") == products::ProductId::kOpenAI);
  REQUIRE(products::ParseProductId("ollama") == products::ProductId::kOllama);
  REQUIRE(products::ParseProductId("anthropic") == products::ProductId::kAnthropic);
  REQUIRE_FALSE(products::ParseProductId("gpt").has_value());

  REQUIRE(std::string(products::ProductName(products::ProductId::kWorkBuddy)) == "workbuddy");
  REQUIRE(std::string(products::ProductName(products::ProductId::kAnthropic)) == "anthropic");
}

TEST_CASE("A session spec carries only the agent and the reasoning override", "[model-binding]") {
  SessionSpec chosen;
  chosen.agent_name = "chat";

  const boost::json::value written = chosen.Serialize();
  REQUIRE(written.as_object().count("agent_name") == 1);
  REQUIRE(written.as_object().count("reasoning_effort_override") == 0);

  chosen.overrides["reasoning_effort"] = boost::json::value("low");

  const auto restored = SessionSpec::Deserialize(chosen.Serialize());
  REQUIRE(restored.has_value());
  REQUIRE(restored->agent_name == "chat");
  REQUIRE(restored->overrides.at("reasoning_effort") == "low");
  REQUIRE(restored->ReasoningEffortOverride() == products::ReasoningEffort::kLow);
}

TEST_CASE("Editing agents.json is enough to change the model binding", "[model-binding]") {
  EndpointSourceFixture fixture;

  {
    ScopedWorkingDir in_workspace(fixture.root());
    auto runtime = app::BuildRuntime(Runtime::Options{});
    runtime->Initialize();
    REQUIRE(runtime->CurrentModelBinding().temperature == Catch::Approx(0.3f));
  }

  fixture.Write(0.9f);

  {
    ScopedWorkingDir in_workspace(fixture.root());
    auto runtime = app::BuildRuntime(Runtime::Options{});
    runtime->Initialize();
    REQUIRE(runtime->CurrentModelBinding().temperature == Catch::Approx(0.9f));
  }
}

TEST_CASE("Switching the model binding keeps the agent and the tooling", "[model-binding]") {
  EndpointSourceFixture fixture;
  ScopedWorkingDir in_workspace(fixture.root());
  auto runtime = app::BuildRuntime(Runtime::Options{});
  runtime->Initialize();

  REQUIRE(runtime->CurrentModelBinding().model == "test-model");
  const auto names_before = runtime->Agents().AgentNames();

  products::ModelBinding replacement = runtime->CurrentModelBinding();
  replacement.model = "other-model";
  runtime->SwitchModelBinding(replacement);

  REQUIRE(runtime->CurrentModelBinding().model == "other-model");
  REQUIRE(runtime->DefaultSession() != nullptr);
  REQUIRE(runtime->DefaultSession()->Spec().agent_name == "chat");
  REQUIRE(runtime->Agents().AgentNames() == names_before);
}

TEST_CASE("Switching the model binding takes the key of the product it names", "[model-binding]") {
  EndpointSourceFixture fixture;
  ScopedWorkingDir in_workspace(fixture.root());
  ScopedEnvVar openai("OPENAI_API_KEY", "the-openai-key");
  ScopedEnvVar workbuddy("TENCENT_API_KEY", "the-workbuddy-key");

  auto runtime = app::BuildRuntime(Runtime::Options{});
  runtime->Initialize();
  REQUIRE(runtime->CurrentModelBinding().api_key == "the-openai-key");

  products::ModelBinding replacement = runtime->CurrentModelBinding();
  replacement.product = products::ProductId::kWorkBuddy;
  replacement.protocol = products::Protocol::kChatCompletions;
  runtime->SwitchModelBinding(replacement);

  REQUIRE(runtime->CurrentModelBinding().api_key == "the-workbuddy-key");
}

TEST_CASE("A session this build cannot read is backed up", "[model-binding]") {
  EndpointSourceFixture fixture;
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
    auto runtime = app::BuildRuntime(Runtime::Options{});
    runtime->Initialize();
    runtime->Shutdown();
  }

  REQUIRE(fs::exists(backup_path));
  REQUIRE_FALSE(fs::exists(session_path));
}

TEST_CASE("A product name is one product, and the table answers for all of them", "[model-binding]") {
  for (const char* name : {"ollama", "openai", "deepseek", "nim", "workbuddy",
                          "anthropic", "llamacpp"}) {
    const std::optional<products::ProductId> id = products::ParseProductId(name);
    REQUIRE(id.has_value());
    REQUIRE(std::string(products::ProductName(*id)) == name);
    REQUIRE_FALSE(products::DefaultAddressFor(*id).empty());
  }
}

TEST_CASE("A product names its routes, and only some have more than one", "[model-binding]") {
  for (const products::Product& product : products::Products()) {
    REQUIRE_FALSE(product.routes.empty());
    REQUIRE(products::CarriesProtocol(product.id, product.routes.front().protocol));
    for (const products::RouteSpec& variant : product.routes) {
      REQUIRE(products::CarriesProtocol(product.id, variant.protocol));
      REQUIRE_FALSE(variant.default_address.empty());
      REQUIRE_FALSE(llm::ShapeOf(variant).endpoint_path.empty());
      REQUIRE(std::string(products::ProtocolName(variant.protocol)) ==
              std::string(products::ProtocolNames()[
                  static_cast<size_t>(variant.protocol)]));
    }
    REQUIRE(products::DefaultAddressFor(product.id) == product.routes.front().default_address);
  }
}

TEST_CASE("Ollama carries its local and cloud routes under one product", "[model-binding]") {
  REQUIRE(products::CarriesProtocol(products::ProductId::kOllama, products::Protocol::kOllamaNative));
  REQUIRE(products::CarriesProtocol(products::ProductId::kOllama, products::Protocol::kChatCompletions));
  REQUIRE(products::DefaultAddressFor(products::ProductId::kOllama, products::Protocol::kOllamaNative) ==
          "http://localhost:11434");
  REQUIRE(products::DefaultAddressFor(products::ProductId::kOllama, products::Protocol::kChatCompletions) ==
          "https://ollama.com/v1");
  REQUIRE_FALSE(products::RouteKeyRequired(products::ProductId::kOllama, products::Protocol::kOllamaNative));
  REQUIRE(products::RouteKeyRequired(products::ProductId::kOllama, products::Protocol::kChatCompletions));
}

TEST_CASE("Two products answer two protocols, and each route keeps its own address", "[model-binding]") {
  REQUIRE(products::Products().size() == 7);
  REQUIRE(products::CarriesProtocol(products::ProductId::kWorkBuddy, products::Protocol::kChatCompletions));
  REQUIRE(products::DefaultAddressFor(products::ProductId::kWorkBuddy, products::Protocol::kChatCompletions) ==
          "https://www.workbuddy.cn/v2");
  REQUIRE(products::CarriesProtocol(products::ProductId::kOpenAI, products::Protocol::kResponses));
  REQUIRE(products::CarriesProtocol(products::ProductId::kNim, products::Protocol::kResponses));
  REQUIRE(products::DefaultAddressFor(products::ProductId::kNim, products::Protocol::kResponses) ==
          "https://integrate.api.nvidia.com/v1");
  CHECK_FALSE(llm::SupportsServerState(
      products::RouteSpecFor(products::ProductId::kNim, products::Protocol::kResponses)));
  CHECK_FALSE(llm::SupportsServerState(
      products::RouteSpecFor(products::ProductId::kOpenAI, products::Protocol::kResponses)));
  REQUIRE(products::CarriesProtocol(products::ProductId::kDeepSeek, products::Protocol::kResponses));
  REQUIRE(products::CarriesProtocol(products::ProductId::kDeepSeek, products::Protocol::kMessages));
  REQUIRE(products::DefaultAddressFor(products::ProductId::kDeepSeek, products::Protocol::kResponses) ==
          "https://api.deepseek.com/v1");
  REQUIRE(products::DefaultAddressFor(products::ProductId::kDeepSeek, products::Protocol::kMessages) ==
          "https://api.deepseek.com/anthropic/v1");
  CHECK_FALSE(llm::SupportsServerState(
      products::RouteSpecFor(products::ProductId::kDeepSeek, products::Protocol::kResponses)));
}

TEST_CASE("A product refuses a protocol it does not declare", "[model-binding]") {
  REQUIRE_FALSE(products::CarriesProtocol(products::ProductId::kOllama, products::Protocol::kMessages));
  try {
    (void)products::RouteSpecFor(products::ProductId::kOllama, products::Protocol::kMessages);
    FAIL("an undeclared route was accepted");
  } catch (const std::system_error& e) {
    const std::string message = e.what();
    REQUIRE(message.find("does not support protocol 'messages'") != std::string::npos);
    REQUIRE(message.find("Supported protocols: ollama-native, chat-completions") != std::string::npos);
  }
}

TEST_CASE("Naming a product reaches it without an agents.json entry", "[model-binding]") {
  const products::ModelBinding nim = products::ModelBindingForProduct("nim");
  REQUIRE(nim.product == products::ProductId::kNim);
  REQUIRE(nim.address == "https://integrate.api.nvidia.com/v1");

  REQUIRE(products::ModelBindingForProduct("deepseek").address == "https://api.deepseek.com/v1");
  REQUIRE(products::ModelBindingForProduct("openai").address == "https://api.openai.com/v1");
}

TEST_CASE("Naming a product this build has not got says which it has", "[model-binding]") {
  try {
    (void)products::ModelBindingForProduct("frobnicate");
    FAIL("a product this build has not got was accepted");
  } catch (const std::system_error& e) {
    const std::string message = e.what();
    REQUIRE(message.find("Unknown product") != std::string::npos);
    REQUIRE(message.find("nim") != std::string::npos);
    REQUIRE(message.find("workbuddy") != std::string::npos);
  }
}

TEST_CASE("A read-only command reads the session's endpoint until a product is named",
          "[model-binding]") {
  EndpointSourceFixture fixture;
  ScopedWorkingDir in_workspace(fixture.root());
  auto runtime = app::BuildRuntime(Runtime::Options{});
  runtime->Initialize();

  const products::ModelBinding inherited = cli::ReadOnlyModelBinding("", "", *runtime);
  REQUIRE(inherited.product == runtime->CurrentModelBinding().product);

  const products::ModelBinding before = runtime->CurrentModelBinding();
  const products::ModelBinding named = cli::ReadOnlyModelBinding("nim", "", *runtime);
  REQUIRE(named.product == products::ProductId::kNim);
  REQUIRE(runtime->CurrentModelBinding().product == before.product);
  REQUIRE(runtime->CurrentModelBinding().model == before.model);

  REQUIRE(cli::ReadOnlyModelBinding("", "chosen", *runtime).model == "chosen");
  REQUIRE(cli::ReadOnlyModelBinding("nim", "chosen", *runtime).model == "chosen");
}

TEST_CASE("Every protocol declares what it can carry", "[model-binding][protocol]") {
  const std::span<const pu::llm::ProtocolSpec> specs = pu::llm::ProtocolSpecs();
  REQUIRE(specs.size() == static_cast<std::size_t>(products::kProtocolCount));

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

// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_approx.hpp>
#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "pu/cli/cli.hpp"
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

TEST_CASE("A model binding keeps a thinking level through a round trip", "[model-binding]") {
  model::ModelBinding cfg;
  cfg.product = model::ProductId::kDeepSeek;
  cfg.protocol = model::Protocol::kChatCompletions;
  cfg.address = "http://127.0.0.1:1";
  cfg.model = "test-model";
  cfg.route_values["thinking"] = "high";

  const model::ModelBinding read =
      boost::json::value_to<model::ModelBinding>(boost::json::value_from(cfg));

  REQUIRE(read.Thinking() == "high");
  REQUIRE(read.model == "test-model");
}

TEST_CASE("A key the route does not name is refused when the model binding is read",
          "[model-binding]") {
  boost::json::value raw = {
      {"product", "anthropic"},
      {"protocol", "messages"},
      {"address", "http://127.0.0.1:1"},
      {"model", "test-model"},
      {"thinking", "high"},
  };

  const auto refusal = [](const boost::json::value& endpoint) {
    try {
      boost::json::value_to<model::ModelBinding>(endpoint);
    } catch (const std::system_error& e) {
      return std::string(e.what());
    }
    return std::string();
  };

  REQUIRE(refusal(raw).starts_with(
      "'endpoint.thinking' does not belong to anthropic messages; it carries thinking_budget"));

  raw = {
      {"product", "deepseek"},
      {"protocol", "chat-completions"},
      {"address", "http://127.0.0.1:1"},
      {"model", "test-model"},
      {"thinking_budget", 4096},
  };

  REQUIRE(refusal(raw).starts_with(
      "'endpoint.thinking_budget' does not belong to deepseek chat-completions; "
      "it carries thinking"));
}

TEST_CASE("A level is a word the file names, whatever the route", "[model-binding]") {
  // Which words exist is the model's answer, read from its catalogue; the route
  // has no list of its own to check against, so the file's word is kept as written.
  boost::json::value raw = {
      {"product", "openai"},
      {"protocol", "chat-completions"},
      {"address", "http://127.0.0.1:1"},
      {"model", "test-model"},
      {"thinking", "ultra"},
  };

  REQUIRE(boost::json::value_to<model::ModelBinding>(raw).Thinking() == "ultra");

  // A word this build has never heard of is not a reason to forget the word: the
  // product is the one that answers it, and the file keeps what its author wrote.
  raw.as_object()["thinking"] = "made-up-word";
  REQUIRE(boost::json::value_to<model::ModelBinding>(raw).Thinking() == "made-up-word");
}

TEST_CASE("A route owns its usage aliases and reported billing", "[model-binding][usage]") {
  const model::RouteSpec& workbuddy =
      model::RouteSpecFor(model::ProductId::kWorkBuddy, model::Protocol::kChatCompletions);
  REQUIRE(workbuddy.usage_shape.usage_field == "usage");
  REQUIRE(workbuddy.usage_shape.cached_token_fields.size() == 3);
  REQUIRE(workbuddy.billing.kind == model::BillingKind::kReported);
  REQUIRE(workbuddy.billing.field == "credit");
  REQUIRE(workbuddy.billing.unit == "credits");

  const model::RouteSpec& openai =
      model::RouteSpecFor(model::ProductId::kOpenAI, model::Protocol::kChatCompletions);
  REQUIRE(openai.billing.kind == model::BillingKind::kNone);
}

TEST_CASE("A model binding keeps its type through a round trip", "[model-binding]") {
  for (const model::ProductId type : {model::ProductId::kOllama, model::ProductId::kOpenAI,
                                         model::ProductId::kWorkBuddy}) {
    model::ModelBinding cfg;
    cfg.product = type;
    cfg.address = "https://example.invalid/v1";
    cfg.model = "test-model";

    const model::ModelBinding read =
        boost::json::value_to<model::ModelBinding>(boost::json::value_from(cfg));

    REQUIRE(read.product == type);
  }
}

TEST_CASE("A stored endpoint naming a product this build has not got is refused", "[model-binding]") {
  const boost::json::value stored = {
      {"product", "some-product"}, {"address", "https://example.invalid/v1"}, {"model", "test-model"}};

  REQUIRE_THROWS_AS(boost::json::value_to<model::ModelBinding>(stored), std::system_error);
}

TEST_CASE("A stored endpoint naming no product is refused rather than defaulted", "[model-binding]") {
  for (const boost::json::value& stored :
       {boost::json::value{{"address", "https://example.invalid/v1"}, {"model", "test-model"}},
        boost::json::value{{"type", "openai"}, {"address", "https://example.invalid/v1"},
                           {"model", "test-model"}},
        boost::json::value{{"product", ""}, {"model", "test-model"}}}) {
    REQUIRE_THROWS_AS(boost::json::value_to<model::ModelBinding>(stored), std::system_error);
  }
}

TEST_CASE("A type is named the same way in configuration and in an answer", "[model-binding]") {
  REQUIRE(model::ParseProductId("workbuddy") == model::ProductId::kWorkBuddy);
  REQUIRE(model::ParseProductId("openai") == model::ProductId::kOpenAI);
  REQUIRE(model::ParseProductId("ollama") == model::ProductId::kOllama);
  REQUIRE(model::ParseProductId("anthropic") == model::ProductId::kAnthropic);
  REQUIRE_FALSE(model::ParseProductId("gpt").has_value());

  REQUIRE(std::string(model::ProductName(model::ProductId::kWorkBuddy)) == "workbuddy");
  REQUIRE(std::string(model::ProductName(model::ProductId::kAnthropic)) == "anthropic");
}

TEST_CASE("A session spec carries only the agent and the thinking override", "[model-binding]") {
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
  REQUIRE(restored->ThinkingOverride() == "low");
}

TEST_CASE("Editing agents.json is enough to change the model binding", "[model-binding]") {
  EndpointSourceFixture fixture;

  {
    ScopedWorkingDir in_workspace(fixture.root());
    Runtime runtime;
    runtime.Initialize();
    REQUIRE(runtime.CurrentModelBinding().temperature == Catch::Approx(0.3f));
  }

  fixture.Write(0.9f);

  {
    ScopedWorkingDir in_workspace(fixture.root());
    Runtime runtime;
    runtime.Initialize();
    REQUIRE(runtime.CurrentModelBinding().temperature == Catch::Approx(0.9f));
  }
}

TEST_CASE("Switching the model binding keeps the agent and the tooling", "[model-binding]") {
  EndpointSourceFixture fixture;
  ScopedWorkingDir in_workspace(fixture.root());
  Runtime runtime;
  runtime.Initialize();

  REQUIRE(runtime.CurrentModelBinding().model == "test-model");
  const auto names_before = runtime.Agents().AgentNames();

  model::ModelBinding replacement = runtime.CurrentModelBinding();
  replacement.model = "other-model";
  runtime.SwitchModelBinding(replacement);

  REQUIRE(runtime.CurrentModelBinding().model == "other-model");
  REQUIRE(runtime.DefaultSession() != nullptr);
  REQUIRE(runtime.DefaultSession()->Spec().agent_name == "chat");
  REQUIRE(runtime.Agents().AgentNames() == names_before);
}

TEST_CASE("Switching the model binding takes the key of the product it names", "[model-binding]") {
  EndpointSourceFixture fixture;
  ScopedWorkingDir in_workspace(fixture.root());
  ScopedEnvVar openai("OPENAI_API_KEY", "the-openai-key");
  ScopedEnvVar workbuddy("TENCENT_API_KEY", "the-workbuddy-key");

  Runtime runtime;
  runtime.Initialize();
  REQUIRE(runtime.CurrentModelBinding().api_key == "the-openai-key");

  model::ModelBinding replacement = runtime.CurrentModelBinding();
  replacement.product = model::ProductId::kWorkBuddy;
  replacement.protocol = model::Protocol::kChatCompletions;
  runtime.SwitchModelBinding(replacement);

  REQUIRE(runtime.CurrentModelBinding().api_key == "the-workbuddy-key");
}

TEST_CASE("A session this build cannot read is discarded", "[model-binding]") {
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
    Runtime runtime;
    runtime.Initialize();
    runtime.Shutdown();
  }

  REQUIRE_FALSE(fs::exists(backup_path));
  REQUIRE_FALSE(fs::exists(session_path));
}

TEST_CASE("A product name is one product, and the table answers for all of them", "[model-binding]") {
  for (const char* name : {"ollama", "openai", "deepseek", "nim", "workbuddy",
                          "anthropic", "llamacpp"}) {
    const std::optional<model::ProductId> id = model::ParseProductId(name);
    REQUIRE(id.has_value());
    REQUIRE(std::string(model::ProductName(*id)) == name);
    REQUIRE_FALSE(model::DefaultAddressFor(*id).empty());
  }
}

TEST_CASE("A product names its routes, and only some have more than one", "[model-binding]") {
  for (const model::Product& product : model::Products()) {
    REQUIRE_FALSE(product.routes.empty());
    REQUIRE(model::CarriesProtocol(product.id, product.routes.front().protocol));
    for (const model::RouteSpec& variant : product.routes) {
      REQUIRE(model::CarriesProtocol(product.id, variant.protocol));
      REQUIRE_FALSE(variant.default_address.empty());
      REQUIRE_FALSE(llm::ShapeOf(variant).endpoint_path.empty());
      REQUIRE(std::string(model::ProtocolName(variant.protocol)) ==
              std::string(model::ProtocolNames()[
                  static_cast<size_t>(variant.protocol)]));
    }
    REQUIRE(model::DefaultAddressFor(product.id) == product.routes.front().default_address);
  }
}

TEST_CASE("Ollama carries its local and cloud routes under one product", "[model-binding]") {
  REQUIRE(model::CarriesProtocol(model::ProductId::kOllama, model::Protocol::kOllamaNative));
  REQUIRE(model::CarriesProtocol(model::ProductId::kOllama, model::Protocol::kChatCompletions));
  REQUIRE(model::DefaultAddressFor(model::ProductId::kOllama, model::Protocol::kOllamaNative) ==
          "http://localhost:11434");
  REQUIRE(model::DefaultAddressFor(model::ProductId::kOllama, model::Protocol::kChatCompletions) ==
          "https://ollama.com/v1");
  REQUIRE_FALSE(model::RouteKeyRequired(model::ProductId::kOllama, model::Protocol::kOllamaNative));
  REQUIRE(model::RouteKeyRequired(model::ProductId::kOllama, model::Protocol::kChatCompletions));
}

TEST_CASE("Two products answer two protocols, and each route keeps its own address", "[model-binding]") {
  REQUIRE(model::Products().size() == 7);
  REQUIRE(model::CarriesProtocol(model::ProductId::kWorkBuddy, model::Protocol::kChatCompletions));
  REQUIRE(model::DefaultAddressFor(model::ProductId::kWorkBuddy, model::Protocol::kChatCompletions) ==
          "https://www.workbuddy.cn/v2");
  REQUIRE(model::CarriesProtocol(model::ProductId::kOpenAI, model::Protocol::kResponses));
  REQUIRE(model::CarriesProtocol(model::ProductId::kNim, model::Protocol::kResponses));
  REQUIRE(model::DefaultAddressFor(model::ProductId::kNim, model::Protocol::kResponses) ==
          "https://integrate.api.nvidia.com/v1");
}

TEST_CASE("A route the row does not list is still a route", "[model-binding]") {
  REQUIRE_FALSE(model::CarriesProtocol(model::ProductId::kOllama, model::Protocol::kMessages));
  const model::RouteSpec& derived =
      model::EffectiveRoute(model::ProductId::kOllama, model::Protocol::kMessages);
  REQUIRE(derived.protocol == model::Protocol::kMessages);
  REQUIRE(llm::ShapeOf(derived).endpoint_path == "/messages");
  REQUIRE_FALSE(derived.default_address.empty());

  REQUIRE_FALSE(model::CarriesProtocol(model::ProductId::kWorkBuddy, model::Protocol::kResponses));
  const model::RouteSpec& derived_responses =
      model::EffectiveRoute(model::ProductId::kWorkBuddy, model::Protocol::kResponses);
  REQUIRE(derived_responses.protocol == model::Protocol::kResponses);
  REQUIRE(llm::ShapeOf(derived_responses).endpoint_path == "/responses");
}

TEST_CASE("Naming a product reaches it without an agents.json entry", "[model-binding]") {
  const model::ModelBinding nim = model::ModelBindingForProduct("nim");
  REQUIRE(nim.product == model::ProductId::kNim);
  REQUIRE(nim.address == "https://integrate.api.nvidia.com/v1");

  REQUIRE(model::ModelBindingForProduct("deepseek").address == "https://api.deepseek.com/v1");
  REQUIRE(model::ModelBindingForProduct("openai").address == "https://api.openai.com/v1");
}

TEST_CASE("Naming a product this build has not got says which it has", "[model-binding]") {
  try {
    (void)model::ModelBindingForProduct("frobnicate");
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
  Runtime runtime;
  runtime.Initialize();

  const model::ModelBinding inherited = cli::ReadOnlyModelBinding("", "", runtime);
  REQUIRE(inherited.product == runtime.CurrentModelBinding().product);

  const model::ModelBinding before = runtime.CurrentModelBinding();
  const model::ModelBinding named = cli::ReadOnlyModelBinding("nim", "", runtime);
  REQUIRE(named.product == model::ProductId::kNim);
  REQUIRE(runtime.CurrentModelBinding().product == before.product);
  REQUIRE(runtime.CurrentModelBinding().model == before.model);

  REQUIRE(cli::ReadOnlyModelBinding("", "chosen", runtime).model == "chosen");
  REQUIRE(cli::ReadOnlyModelBinding("nim", "chosen", runtime).model == "chosen");
}

TEST_CASE("Every protocol declares what it can carry", "[model-binding][protocol]") {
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

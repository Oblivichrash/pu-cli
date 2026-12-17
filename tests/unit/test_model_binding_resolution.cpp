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
             {"vendor", "openai"},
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
  cfg.vendor = model::VendorId::kDeepSeek;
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
      {"vendor", "anthropic"},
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
      {"vendor", "deepseek"},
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
      {"vendor", "openai"},
      {"protocol", "chat-completions"},
      {"address", "http://127.0.0.1:1"},
      {"model", "test-model"},
      {"thinking", "ultra"},
  };

  REQUIRE(boost::json::value_to<model::ModelBinding>(raw).Thinking() == "ultra");

  // A word this build has never heard of is not a reason to forget the word: the
  // vendor is the one that answers it, and the file keeps what its author wrote.
  raw.as_object()["thinking"] = "made-up-word";
  REQUIRE(boost::json::value_to<model::ModelBinding>(raw).Thinking() == "made-up-word");
}

TEST_CASE("A route owns its usage aliases and reported billing", "[model-binding][usage]") {
  const model::RouteSpec& tencent =
      model::RouteSpecFor(model::VendorId::kTencent, model::Protocol::kChatCompletions);
  REQUIRE(tencent.usage_shape.usage_field == "usage");
  REQUIRE(tencent.usage_shape.cached_token_fields.size() == 3);
  REQUIRE(tencent.billing.kind == model::BillingKind::kReported);
  REQUIRE(tencent.billing.field == "credit");
  REQUIRE(tencent.billing.unit == "credits");

  const model::RouteSpec& openai =
      model::RouteSpecFor(model::VendorId::kOpenAI, model::Protocol::kChatCompletions);
  REQUIRE(openai.billing.kind == model::BillingKind::kNone);
}

TEST_CASE("A model binding keeps its type through a round trip", "[model-binding]") {
  for (const model::VendorId type : {model::VendorId::kOllama, model::VendorId::kOpenAI,
                                         model::VendorId::kTencent}) {
    model::ModelBinding cfg;
    cfg.vendor = type;
    cfg.address = "https://example.invalid/v1";
    cfg.model = "test-model";

    const model::ModelBinding read =
        boost::json::value_to<model::ModelBinding>(boost::json::value_from(cfg));

    REQUIRE(read.vendor == type);
  }
}

TEST_CASE("A stored endpoint naming a vendor this build has not got is refused", "[model-binding]") {
  const boost::json::value stored = {
      {"vendor", "some-vendor"}, {"address", "https://example.invalid/v1"}, {"model", "test-model"}};

  REQUIRE_THROWS_AS(boost::json::value_to<model::ModelBinding>(stored), std::system_error);
}

TEST_CASE("A stored endpoint naming no vendor is refused rather than defaulted", "[model-binding]") {
  for (const boost::json::value& stored :
       {boost::json::value{{"address", "https://example.invalid/v1"}, {"model", "test-model"}},
        boost::json::value{{"type", "openai"}, {"address", "https://example.invalid/v1"},
                           {"model", "test-model"}},
        boost::json::value{{"vendor", ""}, {"model", "test-model"}}}) {
    REQUIRE_THROWS_AS(boost::json::value_to<model::ModelBinding>(stored), std::system_error);
  }
}

TEST_CASE("A type is named the same way in configuration and in an answer", "[model-binding]") {
  REQUIRE(model::ParseVendorId("tencent") == model::VendorId::kTencent);
  REQUIRE(model::ParseVendorId("openai") == model::VendorId::kOpenAI);
  REQUIRE(model::ParseVendorId("ollama") == model::VendorId::kOllama);
  REQUIRE(model::ParseVendorId("anthropic") == model::VendorId::kAnthropic);
  REQUIRE_FALSE(model::ParseVendorId("gpt").has_value());

  REQUIRE(std::string(model::VendorName(model::VendorId::kTencent)) == "tencent");
  REQUIRE(std::string(model::VendorName(model::VendorId::kAnthropic)) == "anthropic");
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

TEST_CASE("Switching the model binding takes the key of the vendor it names", "[model-binding]") {
  EndpointSourceFixture fixture;
  ScopedWorkingDir in_workspace(fixture.root());
  ScopedEnvVar openai("OPENAI_API_KEY", "the-openai-key");
  ScopedEnvVar tencent("TENCENT_API_KEY", "the-tencent-key");

  Runtime runtime;
  runtime.Initialize();
  REQUIRE(runtime.CurrentModelBinding().api_key == "the-openai-key");

  model::ModelBinding replacement = runtime.CurrentModelBinding();
  replacement.vendor = model::VendorId::kTencent;
  replacement.protocol = model::Protocol::kChatCompletions;
  runtime.SwitchModelBinding(replacement);

  REQUIRE(runtime.CurrentModelBinding().api_key == "the-tencent-key");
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

TEST_CASE("A vendor name is one product, and the table answers for all of them", "[model-binding]") {
  for (const char* name : {"ollama", "openai", "deepseek", "nvidia", "tencent",
                          "anthropic", "llamacpp"}) {
    const std::optional<model::VendorId> id = model::ParseVendorId(name);
    REQUIRE(id.has_value());
    REQUIRE(std::string(model::VendorName(*id)) == name);
    REQUIRE_FALSE(model::DefaultAddressFor(*id).empty());
  }
}

TEST_CASE("A product names its routes, and only some have more than one", "[model-binding]") {
  for (const model::Vendor& vendor : model::Vendors()) {
    REQUIRE_FALSE(vendor.routes.empty());
    REQUIRE(model::CarriesProtocol(vendor.id, vendor.routes.front().protocol));
    for (const model::RouteSpec& variant : vendor.routes) {
      REQUIRE(model::CarriesProtocol(vendor.id, variant.protocol));
      REQUIRE_FALSE(variant.default_address.empty());
      REQUIRE_FALSE(llm::ShapeOf(variant).endpoint_path.empty());
      REQUIRE(std::string(model::ProtocolName(variant.protocol)) ==
              std::string(model::ProtocolNames()[
                  static_cast<size_t>(variant.protocol)]));
    }
    REQUIRE(model::DefaultAddressFor(vendor.id) == vendor.routes.front().default_address);
  }
}

TEST_CASE("Ollama carries its local and cloud routes under one vendor", "[model-binding]") {
  REQUIRE(model::CarriesProtocol(model::VendorId::kOllama, model::Protocol::kOllamaNative));
  REQUIRE(model::CarriesProtocol(model::VendorId::kOllama, model::Protocol::kChatCompletions));
  REQUIRE(model::DefaultAddressFor(model::VendorId::kOllama, model::Protocol::kOllamaNative) ==
          "http://localhost:11434");
  REQUIRE(model::DefaultAddressFor(model::VendorId::kOllama, model::Protocol::kChatCompletions) ==
          "https://ollama.com/v1");
  REQUIRE_FALSE(model::RouteKeyRequired(model::VendorId::kOllama, model::Protocol::kOllamaNative));
  REQUIRE(model::RouteKeyRequired(model::VendorId::kOllama, model::Protocol::kChatCompletions));
}

TEST_CASE("Two products answer two protocols, and each route keeps its own address", "[model-binding]") {
  REQUIRE(model::Vendors().size() == 7);
  REQUIRE(model::CarriesProtocol(model::VendorId::kTencent, model::Protocol::kChatCompletions));
  REQUIRE(model::DefaultAddressFor(model::VendorId::kTencent, model::Protocol::kChatCompletions) ==
          "https://www.workbuddy.cn/v2");
  REQUIRE(model::CarriesProtocol(model::VendorId::kOpenAI, model::Protocol::kResponses));
  REQUIRE(model::CarriesProtocol(model::VendorId::kNim, model::Protocol::kResponses));
  REQUIRE(model::DefaultAddressFor(model::VendorId::kNim, model::Protocol::kResponses) ==
          "https://integrate.api.nvidia.com/v1");
}

TEST_CASE("A route the row does not list is still a route", "[model-binding]") {
  REQUIRE_FALSE(model::CarriesProtocol(model::VendorId::kOllama, model::Protocol::kMessages));
  const model::RouteSpec& derived =
      model::EffectiveRoute(model::VendorId::kOllama, model::Protocol::kMessages);
  REQUIRE(derived.protocol == model::Protocol::kMessages);
  REQUIRE(llm::ShapeOf(derived).endpoint_path == "/messages");
  REQUIRE_FALSE(derived.default_address.empty());

  REQUIRE_FALSE(model::CarriesProtocol(model::VendorId::kTencent, model::Protocol::kResponses));
  const model::RouteSpec& derived_responses =
      model::EffectiveRoute(model::VendorId::kTencent, model::Protocol::kResponses);
  REQUIRE(derived_responses.protocol == model::Protocol::kResponses);
  REQUIRE(llm::ShapeOf(derived_responses).endpoint_path == "/responses");
}

TEST_CASE("Naming a vendor reaches it without an agents.json entry", "[model-binding]") {
  const model::ModelBinding nim = model::ModelBindingForVendor("nvidia");
  REQUIRE(nim.vendor == model::VendorId::kNim);
  REQUIRE(nim.address == "https://integrate.api.nvidia.com/v1");

  REQUIRE(model::ModelBindingForVendor("deepseek").address == "https://api.deepseek.com/v1");
  REQUIRE(model::ModelBindingForVendor("openai").address == "https://api.openai.com/v1");
}

TEST_CASE("Naming a vendor this build has not got says which it has", "[model-binding]") {
  try {
    (void)model::ModelBindingForVendor("frobnicate");
    FAIL("a vendor this build has not got was accepted");
  } catch (const std::system_error& e) {
    const std::string message = e.what();
    REQUIRE(message.find("Unknown vendor") != std::string::npos);
    REQUIRE(message.find("nvidia") != std::string::npos);
    REQUIRE(message.find("tencent") != std::string::npos);
  }
}

TEST_CASE("A read-only command reads the session's endpoint until a vendor is named",
          "[model-binding]") {
  EndpointSourceFixture fixture;
  ScopedWorkingDir in_workspace(fixture.root());
  Runtime runtime;
  runtime.Initialize();

  const model::ModelBinding inherited = cli::ReadOnlyModelBinding("", "", runtime);
  REQUIRE(inherited.vendor == runtime.CurrentModelBinding().vendor);

  const model::ModelBinding before = runtime.CurrentModelBinding();
  const model::ModelBinding named = cli::ReadOnlyModelBinding("nvidia", "", runtime);
  REQUIRE(named.vendor == model::VendorId::kNim);
  REQUIRE(runtime.CurrentModelBinding().vendor == before.vendor);
  REQUIRE(runtime.CurrentModelBinding().model == before.model);

  REQUIRE(cli::ReadOnlyModelBinding("", "chosen", runtime).model == "chosen");
  REQUIRE(cli::ReadOnlyModelBinding("nvidia", "chosen", runtime).model == "chosen");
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

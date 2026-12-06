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
        {"endpoint",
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

TEST_CASE("An endpoint keeps a thinking level through a round trip", "[endpoint]") {
  model::Endpoint cfg;
  cfg.vendor = model::VendorId::kOpenAI;
  cfg.address = "http://127.0.0.1:1";
  cfg.model = "test-model";
  cfg.thinking = ThinkingLevel::kHigh;

  const model::Endpoint read =
      boost::json::value_to<model::Endpoint>(boost::json::value_from(cfg));

  REQUIRE(read.thinking == ThinkingLevel::kHigh);
  REQUIRE(read.model == "test-model");
}

TEST_CASE("An endpoint keeps its type through a round trip", "[endpoint]") {
  for (const model::VendorId type : {model::VendorId::kOllama, model::VendorId::kOpenAI,
                                         model::VendorId::kTencent}) {
    model::Endpoint cfg;
    cfg.vendor = type;
    cfg.address = "https://example.invalid/v1";
    cfg.model = "test-model";

    const model::Endpoint read =
        boost::json::value_to<model::Endpoint>(boost::json::value_from(cfg));

    REQUIRE(read.vendor == type);
  }
}

TEST_CASE("A stored endpoint naming a vendor this build has not got is refused", "[endpoint]") {
  const boost::json::value stored = {
      {"vendor", "some-vendor"}, {"address", "https://example.invalid/v1"}, {"model", "test-model"}};

  REQUIRE_THROWS_AS(boost::json::value_to<model::Endpoint>(stored), pu::GenericError);
}

TEST_CASE("A stored endpoint naming no vendor is refused rather than defaulted", "[endpoint]") {
  // The field was named `type` before the vendor table; a file still carrying it names no
  // vendor, and reading it as ollama would send its turns to an address nobody chose.
  for (const boost::json::value& stored :
       {boost::json::value{{"address", "https://example.invalid/v1"}, {"model", "test-model"}},
        boost::json::value{{"type", "openai"}, {"address", "https://example.invalid/v1"},
                           {"model", "test-model"}},
        boost::json::value{{"vendor", ""}, {"model", "test-model"}}}) {
    REQUIRE_THROWS_AS(boost::json::value_to<model::Endpoint>(stored), pu::GenericError);
  }
}

TEST_CASE("A type is named the same way in configuration and in an answer", "[endpoint]") {
  REQUIRE(model::ParseVendorId("tencent") == model::VendorId::kTencent);
  REQUIRE(model::ParseVendorId("openai") == model::VendorId::kOpenAI);
  REQUIRE(model::ParseVendorId("ollama") == model::VendorId::kOllama);
  REQUIRE(model::ParseVendorId("anthropic") == model::VendorId::kAnthropic);
  REQUIRE_FALSE(model::ParseVendorId("gpt").has_value());

  REQUIRE(std::string(model::VendorName(model::VendorId::kTencent)) == "tencent");
  REQUIRE(std::string(model::VendorName(model::VendorId::kAnthropic)) == "anthropic");
}

TEST_CASE("A session spec carries only the agent and the thinking override", "[endpoint]") {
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

TEST_CASE("Editing agents.json is enough to change the endpoint", "[endpoint]") {
  EndpointSourceFixture fixture;

  {
    ScopedWorkingDir in_workspace(fixture.root());
    Runtime runtime;
    runtime.Initialize();
    REQUIRE(runtime.CurrentEndpoint().temperature == Catch::Approx(0.3f));
  }

  fixture.Write(0.9f);

  {
    ScopedWorkingDir in_workspace(fixture.root());
    Runtime runtime;
    runtime.Initialize();
    REQUIRE(runtime.CurrentEndpoint().temperature == Catch::Approx(0.9f));
  }
}

TEST_CASE("Switching the endpoint keeps the agent and the tooling", "[endpoint]") {
  EndpointSourceFixture fixture;
  ScopedWorkingDir in_workspace(fixture.root());
  Runtime runtime;
  runtime.Initialize();

  REQUIRE(runtime.CurrentEndpoint().model == "test-model");
  const auto names_before = runtime.Agents().AgentNames();

  model::Endpoint replacement = runtime.CurrentEndpoint();
  replacement.model = "other-model";
  runtime.SwitchEndpoint(replacement);

  REQUIRE(runtime.CurrentEndpoint().model == "other-model");
  REQUIRE(runtime.DefaultSession() != nullptr);
  // One agent has one endpoint: the switch replaces the endpoint and nothing else, so the agent
  // keeps its name and no second agent is added to the list.
  REQUIRE(runtime.DefaultSession()->Spec().agent_name == "chat");
  REQUIRE(runtime.Agents().AgentNames() == names_before);
}

TEST_CASE("A session this build cannot read is kept, not overwritten", "[endpoint]") {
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

TEST_CASE("A vendor name is one product, and the table answers for all of them", "[endpoint]") {
  for (const char* name : {"ollama", "ollama-cloud", "openai", "deepseek", "nvidia", "tencent",
                          "anthropic", "llamacpp"}) {
    const std::optional<model::VendorId> id = model::ParseVendorId(name);
    REQUIRE(id.has_value());
    REQUIRE(std::string(model::VendorName(*id)) == name);
    REQUIRE_FALSE(model::DefaultHostFor(*id).empty());
  }
}

TEST_CASE("A product names its routes, and only some have more than one", "[endpoint]") {
  for (const model::Vendor& vendor : model::Vendors()) {
    REQUIRE_FALSE(vendor.routes.empty());
    REQUIRE(model::CarriesProtocol(vendor.id, vendor.routes.front().protocol));
    for (const model::RouteSpec& variant : vendor.routes) {
      REQUIRE(model::CarriesProtocol(vendor.id, variant.protocol));
      REQUIRE_FALSE(variant.default_address.empty());
      REQUIRE_FALSE(variant.endpoint_path.empty());
      REQUIRE(std::string(model::ProtocolName(variant.protocol)) ==
              std::string(model::ProtocolNames()[
                  static_cast<size_t>(variant.protocol)]));
    }
    // Absent a protocol an endpoint takes the first route, so the two must agree.
    REQUIRE(model::DefaultHostFor(vendor.id) == vendor.routes.front().default_address);
  }
}

TEST_CASE("Two products answer two protocols, and each route keeps its own address", "[endpoint]") {
  REQUIRE(model::Vendors().size() == 8);
  REQUIRE(model::CarriesProtocol(model::VendorId::kTencent, model::Protocol::kChatCompletions));
  REQUIRE(model::DefaultHostFor(model::VendorId::kTencent, model::Protocol::kChatCompletions) ==
          "https://copilot.tencent.com/v2");
  REQUIRE(model::CarriesProtocol(model::VendorId::kOpenAI, model::Protocol::kResponses));
  REQUIRE(model::CarriesProtocol(model::VendorId::kNim, model::Protocol::kResponses));
  REQUIRE(model::DefaultHostFor(model::VendorId::kNim, model::Protocol::kResponses) ==
          "https://integrate.api.nvidia.com/v1");
}

// A row says what is unusual about a product, not what the product is allowed to speak: a
// protocol the row never mentions is still reachable, and is assembled from the protocol table.
TEST_CASE("A route the row does not list is still a route", "[endpoint]") {
  REQUIRE_FALSE(model::CarriesProtocol(model::VendorId::kOllama, model::Protocol::kMessages));
  const model::RouteSpec& derived =
      model::EffectiveRoute(model::VendorId::kOllama, model::Protocol::kMessages);
  REQUIRE(derived.protocol == model::Protocol::kMessages);
  REQUIRE(derived.endpoint_path == "/messages");
  REQUIRE_FALSE(derived.default_address.empty());

  // A route the product stops declaring leaves the page's menu, and a file naming it still
  // derives: the protocol table, not the product, is what makes an unlisted route reachable.
  REQUIRE_FALSE(model::CarriesProtocol(model::VendorId::kTencent, model::Protocol::kResponses));
  const model::RouteSpec& derived_responses =
      model::EffectiveRoute(model::VendorId::kTencent, model::Protocol::kResponses);
  REQUIRE(derived_responses.protocol == model::Protocol::kResponses);
  REQUIRE(derived_responses.endpoint_path == "/responses");
}

TEST_CASE("Naming a vendor reaches it without an agents.json entry", "[endpoint]") {
  const model::Endpoint nim = model::EndpointForVendor("nvidia");
  REQUIRE(nim.vendor == model::VendorId::kNim);
  REQUIRE(nim.address == "https://integrate.api.nvidia.com/v1");

  // Two products on one protocol keep their own hosts, which is why the vendor names the
  // product and not the protocol format.
  REQUIRE(model::EndpointForVendor("deepseek").address == "https://api.deepseek.com/v1");
  REQUIRE(model::EndpointForVendor("openai").address == "https://api.openai.com/v1");
}

TEST_CASE("Naming a vendor this build has not got says which it has", "[endpoint]") {
  try {
    (void)model::EndpointForVendor("frobnicate");
    FAIL("a vendor this build has not got was accepted");
  } catch (const pu::GenericError& e) {
    const std::string message = e.what();
    REQUIRE(message.find("Unknown vendor") != std::string::npos);
    // The candidates, since a name typed from memory is the case this guards.
    REQUIRE(message.find("nvidia") != std::string::npos);
    REQUIRE(message.find("tencent") != std::string::npos);
  }
}

TEST_CASE("A read-only command reads the session's endpoint until a vendor is named",
          "[endpoint]") {
  EndpointSourceFixture fixture;
  ScopedWorkingDir in_workspace(fixture.root());
  Runtime runtime;
  runtime.Initialize();

  // No vendor, no model: the session's own endpoint, which is what `pu models` and
  // `pu probe` read when a caller names neither.
  const model::Endpoint inherited = cli::ReadOnlyEndpoint("", "", runtime);
  REQUIRE(inherited.vendor == runtime.CurrentEndpoint().vendor);

  // A named vendor is built from the table and never adopted.
  const model::Endpoint before = runtime.CurrentEndpoint();
  const model::Endpoint named = cli::ReadOnlyEndpoint("nvidia", "", runtime);
  REQUIRE(named.vendor == model::VendorId::kNim);
  REQUIRE(runtime.CurrentEndpoint().vendor == before.vendor);
  REQUIRE(runtime.CurrentEndpoint().model == before.model);

  // `--model` is honoured in both branches. It used to be read only when a vendor
  // was named, so `pu probe --model X` silently kept the agent's model.
  REQUIRE(cli::ReadOnlyEndpoint("", "chosen", runtime).model == "chosen");
  REQUIRE(cli::ReadOnlyEndpoint("nvidia", "chosen", runtime).model == "chosen");
}

TEST_CASE("Every protocol declares what it can carry", "[endpoint][protocol]") {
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

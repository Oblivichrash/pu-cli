// SPDX-License-Identifier: GPL-3.0-only

#include "pu/config/agents.hpp"
#include "pu/config/agent_setup.hpp"
#include "pu/model/endpoint.hpp"
#include "tests/mocks/mock_http_client.hpp"
#include "tests/mocks/test_helpers.hpp"
#include "pu/core/base.hpp"
#include "pu/core/json.hpp"
#include "pu/core/logging.hpp"
#include "pu/llm/llm_provider.hpp"
#include "pu/llm/model_factory.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fstream>
#include <filesystem>

using namespace pu;
using namespace pu::tests;

namespace fs = std::filesystem;

struct TempConfigFile {
  fs::path path;
  TempConfigFile() { path = UniqueTempPath("pu_test_agents").string() + ".json"; }
  ~TempConfigFile() {
    std::error_code ec;
    fs::remove(path, ec);
  }
  void write(const std::string& content) {
    std::ofstream file(path);
    file << content;
  }
};

namespace {

void WriteAgentsConfigForTest(const std::string& config_path, const config::AgentEntry& entry) {
  json::value j = {
      {"name", entry.name},
      {"description", entry.description},
  };
  json::value security = {
      {"sandbox_root", entry.security.sandbox_root},
      {"max_command_length", entry.security.max_command_length},
  };
  security.as_object()["forbidden_patterns"] =
      boost::json::value_from(entry.security.forbidden_patterns);
  j.as_object()["security"] = security;

  json::value endpoint = {
      {"vendor", (entry.endpoint.vendor == model::VendorId::kOpenAI) ? "openai" : "ollama"},
      {"protocol", std::string(model::ProtocolName(entry.endpoint.protocol))},
      {"address", entry.endpoint.address},
      {"model", entry.endpoint.model},
      {"temperature", entry.endpoint.temperature},
      {"thinking", ThinkingLevelName(entry.endpoint.thinking)},
  };
  if (entry.endpoint.api_key) endpoint.as_object()["api_key"] = *entry.endpoint.api_key;
  if (entry.endpoint.context_window) {
    endpoint.as_object()["context_window"] = *entry.endpoint.context_window;
  }
  if (entry.endpoint.system_prompt)
    endpoint.as_object()["system_prompt"] = *entry.endpoint.system_prompt;
  j.as_object()["endpoint"] = endpoint;

  if (!entry.mcp_servers.empty()) {
    json::array mcp_array;
    for (const auto& srv : entry.mcp_servers) {
      json::value srv_json = {
          {"name", srv.name},
          {"command", srv.command},
      };
      srv_json.as_object()["args"] = boost::json::value_from(srv.args);
      if (!srv.url.empty()) srv_json.as_object()["url"] = srv.url;
      if (!srv.headers.empty()) {
        json::value headers = json::object{};
        for (const auto& [k, v] : srv.headers) headers.as_object()[k] = v;
        srv_json.as_object()["headers"] = headers;
      }
      mcp_array.push_back(srv_json);
    }
    j.as_object()["mcp_servers"] = mcp_array;
  }

  std::ofstream file(config_path);
  if (!file.is_open()) throw pu::GenericError("Failed to open config file for writing: " + config_path);
  file << json::PrettyPrint(j);
}

}  // namespace

TEST_CASE("FindConfigPath prefers the workspace's .pu/agents.json", "[agent_config]") {
  auto dir = UniqueTempPath("pu_findconfig_project");
  auto home = UniqueTempPath("pu_findconfig_home");
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::remove_all(home, ec);
  fs::create_directories(dir / ".pu");
  fs::create_directories(home);

  ScopedWorkspaceRoot root(dir);

  {
    ScopedEnvVar env("HOME", home.string());
    std::ofstream f(dir / ".pu" / "agents.json");
    f << "{}";

    // The answer is the file this run is about, given as a path that can be opened from
    // anywhere: a relative "./.pu/agents.json" would mean a different file to a caller that
    // had since changed directory.
    REQUIRE(config::FindConfigPath() == (dir / ".pu" / "agents.json").string());
  }

  fs::remove_all(dir, ec);
  fs::remove_all(home, ec);
}

TEST_CASE("FindConfigPath falls back to ~/.pu/agents.json", "[agent_config]") {
  auto dir = UniqueTempPath("pu_findconfig_project2");
  auto home = UniqueTempPath("pu_findconfig_home2");
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::remove_all(home, ec);
  fs::create_directories(dir);
  fs::create_directories(home / ".pu");

  ScopedWorkspaceRoot root(dir);

  {
    ScopedEnvVar env("HOME", home.string());
    std::ofstream f(home / ".pu" / "agents.json");
    f << "{}";

    REQUIRE(config::FindConfigPath() == (home / ".pu" / "agents.json").string());
  }

  fs::remove_all(dir, ec);
  fs::remove_all(home, ec);
}

TEST_CASE("FindConfigPath reports no configuration when neither location exists", "[agent_config]") {
  auto dir = UniqueTempPath("pu_findconfig_empty");
  auto home = UniqueTempPath("pu_findconfig_empty_home");
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::remove_all(home, ec);
  fs::create_directories(dir);
  fs::create_directories(home);

  ScopedWorkspaceRoot root(dir);

  {
    ScopedEnvVar env("HOME", home.string());
    REQUIRE(config::FindConfigPath().empty());
  }

  fs::remove_all(dir, ec);
  fs::remove_all(home, ec);
}

TEST_CASE("FindServeOptions reads the workspace's own bind and port", "[agent_config]") {
  auto dir = UniqueTempPath("pu_serve_options");
  auto home = UniqueTempPath("pu_serve_options_home");
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::remove_all(home, ec);
  fs::create_directories(dir / ".pu");
  fs::create_directories(home);

  // The options are read from the run's own table, which is the directory named here and not
  // whichever one this process was started in.
  ScopedWorkspaceRoot root(dir);

  {
    ScopedEnvVar env("HOME", home.string());

    {
      std::ofstream f(dir / ".pu" / "agents.json");
      f << R"({"default_agent":"a","agents":[]})";
    }
    REQUIRE_FALSE(config::FindServeOptions().has_value());

    {
      ScopedEnvVar bind_env("PU_TEST_SERVE_BIND", "127.0.0.2");
      {
        std::ofstream f(dir / ".pu" / "agents.json");
        f << R"({"serve":{"bind":"${PU_TEST_SERVE_BIND}","port":8087}})";
      }
      const auto options = config::FindServeOptions();
      REQUIRE(options.has_value());
      REQUIRE(options->port == 8087);
      REQUIRE(options->bind == "127.0.0.2");
    }

    {
      std::ofstream f(dir / ".pu" / "agents.json");
      f << R"({"serve":{"port":70000}})";
      f.close();
      REQUIRE_FALSE(config::FindServeOptions().has_value());
    }

    {
      std::ofstream f(dir / ".pu" / "agents.json");
      f << "{ not json";
      f.close();
      REQUIRE_FALSE(config::FindServeOptions().has_value());
    }
  }

  fs::remove_all(dir, ec);
  fs::remove_all(home, ec);
}

// A file that describes one agent has nothing to choose between and nothing to default to:
// the name is at the top and the endpoint beneath it, which is the whole of what a workspace
// with one agent has to record.
TEST_CASE("A one-agent file uses the top-level name and endpoint shape", "[agent_config][single]") {
  TempConfigFile tmp;
  tmp.write(R"({
    "name": "solo",
    "endpoint": { "vendor": "ollama", "protocol": "ollama-native", "model": "qwen2.5:0.5b" }
  })");

  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  REQUIRE(cfg.name == "solo");
  REQUIRE(cfg.endpoint.vendor == model::VendorId::kOllama);
  REQUIRE(cfg.endpoint.model == "qwen2.5:0.5b");
  // The address was left out, so it is the vendor's own rather than empty: an endpoint with no
  // address named the one the vendor always has.
  REQUIRE(cfg.endpoint.address == model::DefaultHostFor(model::VendorId::kOllama));
}

TEST_CASE("A single-agent file that does not name itself is refused", "[agent_config][single]") {
  TempConfigFile tmp;
  tmp.write(R"({ "endpoint": { "vendor": "ollama", "protocol": "ollama-native", "model": "m" } })");

  // There is no directory and no table to supply the name, and a name is what a session
  // records, so nobody but the file's author can answer it.
  REQUIRE_THROWS_WITH(config::LoadAgentConfig(tmp.path.string()),
                      Catch::Matchers::ContainsSubstring("must name itself"));
}

TEST_CASE("An endpoint that names no key takes the vendor's own variable", "[agent_config][single]") {
  TempConfigFile tmp;
  // No `api_key` at all, which is the ordinary case: the key is a secret in the environment
  // and writing the variable's name in every entry asks the file to restate what the vendor
  // already knows.
  tmp.write(R"({
    "name": "solo",
    "endpoint": { "vendor": "tencent", "protocol": "chat-completions", "model": "deepseek-v4.1-flash" }
  })");

  SECTION("set") {
    ScopedEnvVar env("TENCENT_API_KEY", "sk-from-the-environment");
    const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
    REQUIRE(cfg.endpoint.api_key.has_value());
    REQUIRE(*cfg.endpoint.api_key == "sk-from-the-environment");
  }

  SECTION("unset") {
    // Nothing to take, so nothing is invented: the endpoint has no key and the first turn
    // says so, rather than carrying an empty one that reads as a key which is wrong.
    ScopedEnvVar env("TENCENT_API_KEY", "");
    const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
    REQUIRE(!cfg.endpoint.api_key.has_value());
  }
}

TEST_CASE("A key the file names is not replaced by the environment", "[agent_config][single]") {
  TempConfigFile tmp;
  tmp.write(R"({
    "name": "solo",
    "endpoint": { "vendor": "tencent", "protocol": "chat-completions", "model": "m", "api_key": "${MY_OWN_KEY}" }
  })");

  ScopedEnvVar own("MY_OWN_KEY", "from-the-file");
  ScopedEnvVar vendor("TENCENT_API_KEY", "from-the-vendor");

  // The file's own answer, even though the vendor has one: a written key is the author's
  // choice, and falling back past it would silently use an account they did not name.
  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  REQUIRE(cfg.endpoint.api_key.has_value());
  REQUIRE(*cfg.endpoint.api_key == "from-the-file");
}

TEST_CASE("An explicit empty key stays empty rather than falling back", "[agent_config][single]") {
  TempConfigFile tmp;
  // A variable that is not set: the expansion is empty, and that empty key is the author's
  // answer. Taking the vendor's variable instead would paper over a typo in the name they
  // wrote, which is the mistake this leaves visible.
  tmp.write(R"({
    "name": "solo",
    "endpoint": { "vendor": "tencent", "protocol": "chat-completions", "model": "m", "api_key": "${NOT_SET_ANYWHERE}" }
  })");

  ScopedEnvVar vendor("TENCENT_API_KEY", "from-the-vendor");
  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  // A key that expanded to nothing keeps the empty answer the author wrote rather than the
  // vendor's variable: the variable they named is the one they meant, and taking another one
  // would hide the typo. `pu check` reports this as "(empty)" with a warning.
  REQUIRE(cfg.endpoint.api_key.has_value());
  REQUIRE(cfg.endpoint.api_key->empty());
}

TEST_CASE("A blank key is accepted when its variable holds one", "[setup]") {
  config::SetupChoice choice;
  choice.vendor = model::VendorId::kTencent;
  choice.model = "m";
  // The question offered this variable as the default, so a blank answer is the intended one;
  // refusing it would make the prompt's own instruction unusable.
  ScopedEnvVar env("TENCENT_API_KEY", "sk-from-the-environment");
  REQUIRE_NOTHROW(config::ValidateSetupChoice(choice));
  // And the file names no key, leaving the run to read the variable -- writing it would copy a
  // secret into the workspace for no reason.
  const std::string rendered = config::RenderSetupConfig(choice);
  const boost::json::value parsed = boost::json::parse(rendered);
  REQUIRE(!parsed.at("endpoint").as_object().contains("api_key"));
}

TEST_CASE("A blank key is refused when its variable is unset", "[setup]") {
  config::SetupChoice choice;
  choice.vendor = model::VendorId::kTencent;
  choice.model = "m";
  // Nothing would answer the question, so the turn would fail on its first request somewhere
  // far from this prompt.
  ScopedEnvVar env("TENCENT_API_KEY", "");
  REQUIRE_THROWS_AS(config::ValidateSetupChoice(choice), GenericError);
}

TEST_CASE("Every vendor names a key variable, and the two optional ones take none",
          "[setup]") {
  // A row with no variable was read as "this product needs no key", which made a server the
  // reader had put a key on unreachable -- the address cannot say which kind it is. Naming a
  // variable everywhere and asking `key_required` separately keeps the two questions apart.
  for (const model::Vendor& vendor : model::Vendors()) {
    INFO(vendor.name);
    REQUIRE(!model::ApiKeyEnvFor(vendor.id).empty());
  }

  // A server a reader runs themselves may have been started with a key or without, so a blank
  // answer is a file rather than a mistake: the question says the field may be empty.
  for (const model::VendorId id : {model::VendorId::kLlamaCpp, model::VendorId::kOllama}) {
    INFO(model::VendorName(id));
    REQUIRE(model::VendorKeyRequired(id) == false);
    config::SetupChoice choice;
    choice.vendor = id;
    choice.model = "m";
    REQUIRE_NOTHROW(config::ValidateSetupChoice(choice));
  }

  // The variable, not a rule per vendor, is what a reader sets to reach a server that wants
  // one; and the file that names no key is written with no key rather than an empty one.
  ScopedEnvVar env("LLAMA_API_KEY", "sk-local");
  config::SetupChoice local;
  local.vendor = model::VendorId::kLlamaCpp;
  local.model = "m";
  REQUIRE(model::ApiKeyEnvFor(model::VendorId::kLlamaCpp) == "LLAMA_API_KEY");
  REQUIRE(!boost::json::parse(config::RenderSetupConfig(local))
               .at("endpoint")
               .as_object()
               .contains("api_key"));
}

TEST_CASE("RenderSetupConfig writes the single-agent form with no key when there is none",
          "[setup]") {
  config::SetupChoice choice;
  choice.vendor = model::VendorId::kOllama;
  choice.address = "http://localhost:9999";
  choice.model = "qwen2.5:0.5b";
  choice.agent_name = "default";

  const std::string text = config::RenderSetupConfig(choice);
  const json::value parsed = json::parse(text);

  REQUIRE(text.back() == '\n');
  REQUIRE(!json::HasKey(parsed, "default_agent"));
  REQUIRE(!json::HasKey(parsed, "agents"));
  REQUIRE(boost::json::value_to<std::string>(parsed.at("name")) == "default");
  const auto& endpoint = parsed.at("endpoint").as_object();
  REQUIRE(boost::json::value_to<std::string>(endpoint.at("vendor")) == "ollama");
  REQUIRE(boost::json::value_to<std::string>(endpoint.at("address")) == "http://localhost:9999");
  REQUIRE(boost::json::value_to<std::string>(endpoint.at("model")) == "qwen2.5:0.5b");
  // Absent rather than empty: a file that said `api_key: ""` would read as a key that is
  // wrong, where saying nothing reads as a product that never asked for one.
  REQUIRE(endpoint.find("api_key") == endpoint.end());
}

TEST_CASE("A vendor that reads a key is refused when the choice has none", "[setup]") {
  config::SetupChoice choice;
  choice.vendor = model::VendorId::kOpenAI;
  choice.model = "gpt-4o-mini";

  // A file written without it would fail on the first turn with a message about a header,
  // far from the question that was left blank.
  REQUIRE_THROWS_WITH(config::ValidateSetupChoice(choice),
                      Catch::Matchers::ContainsSubstring("enter one here"));

  // With a key it passes, which is the same check saying yes rather than a second test.
  choice.api_key = "sk-test";
  REQUIRE_NOTHROW(config::ValidateSetupChoice(choice));
}

TEST_CASE("A choice with no model is refused", "[setup]") {
  config::SetupChoice choice;
  choice.vendor = model::VendorId::kOllama;
  choice.model = "   ";

  REQUIRE_THROWS_WITH(config::ValidateSetupChoice(choice),
                      Catch::Matchers::ContainsSubstring("needs a model"));
}

TEST_CASE("A choice with no agent name is refused", "[setup]") {
  config::SetupChoice choice;
  choice.vendor = model::VendorId::kOllama;
  choice.model = "m";
  choice.agent_name = " ";

  REQUIRE_THROWS_WITH(config::ValidateSetupChoice(choice),
                      Catch::Matchers::ContainsSubstring("needs a name"));
}

TEST_CASE("WriteSetupConfig refuses to overwrite a file that is already there", "[setup]") {
  // `<workspace>/.pu/agents.json` is where the writer looks, so the workspace is built first
  // and the file placed where it would have gone. A run reaching this point found no file,
  // so one being there means something else wrote it and it is not this writer's to replace.
  const fs::path workspace = UniqueTempPath("pu_setup_ws");
  std::error_code ec;
  fs::create_directories(workspace / ".pu");
  {
    std::ofstream file(workspace / ".pu" / "agents.json", std::ios::trunc);
    file << R"({ "name": "kept", "endpoint": { "vendor": "ollama", "protocol": "ollama-native", "model": "m" } })";
  }

  config::SetupChoice choice;
  choice.vendor = model::VendorId::kOllama;
  choice.model = "other";

  REQUIRE_THROWS_WITH(config::WriteSetupConfig(choice, workspace.string()),
                      Catch::Matchers::ContainsSubstring("already there"));
  // The file that was there is the one still there.
  const config::AgentEntry kept =
      config::LoadAgentConfig((workspace / ".pu" / "agents.json").string());
  REQUIRE(kept.endpoint.model == "m");

  fs::remove_all(workspace, ec);
}

TEST_CASE("LoadAgentsConfig parses valid JSON", "[agent_config]") {
  TempConfigFile tmp;
  std::string json = R"({
        "name": "chat",
        "description": "Local Chat",
        "endpoint": {
          "vendor": "ollama", "protocol": "ollama-native",
          "address": "http://localhost:11434",
          "model": "qwen3.5:4b",
          "temperature": 0.7
        },
        "security": {
          "sandbox_root": "/tmp"
        }
      })";
  tmp.write(json);

  {
    config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());

    REQUIRE(cfg.name == "chat");
    REQUIRE(cfg.endpoint.vendor == model::VendorId::kOllama);
    REQUIRE(cfg.endpoint.model == "qwen3.5:4b");
    REQUIRE(cfg.security.sandbox_root == "/tmp");
  }
}


TEST_CASE("LoadAgentsConfig throws on missing file", "[agent_config]") {
  REQUIRE_THROWS_AS(config::LoadAgentConfig("/nonexistent/path/agents.json"), std::runtime_error);
}

TEST_CASE("LoadAgentsConfig throws on invalid JSON", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write("not valid json");
  REQUIRE_THROWS_AS(config::LoadAgentConfig(tmp.path.string()), std::runtime_error);
}

TEST_CASE("An endpoint may leave out the address its vendor supplies", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({
        "name": "chat",
        "endpoint": { "vendor": "ollama", "protocol": "ollama-native", "model": "qwen" }
      })");

  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());

  REQUIRE(cfg.endpoint.address == "http://localhost:11434");
}

TEST_CASE("An endpoint without a model is still refused", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({ "name": "chat", "endpoint": { "vendor": "ollama", "protocol": "ollama-native" } })");

  REQUIRE_THROWS_AS(config::LoadAgentConfig(tmp.path.string()), std::runtime_error);
}

TEST_CASE("An endpoint naming no vendor is refused, and says which field is missing",
          "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({ "name": "chat", "endpoint": { "address": "http://localhost", "model": "x" } })");

  try {
    (void)config::LoadAgentConfig(tmp.path.string());
    FAIL("an endpoint with no vendor was accepted");
  } catch (const std::exception& e) {
    REQUIRE(std::string(e.what()).find("Missing vendor") != std::string::npos);
    REQUIRE(std::string(e.what()).find("ollama") != std::string::npos);
  }
}

TEST_CASE("Agents config writer produces valid JSON", "[agent_config]") {
  TempConfigFile tmp;
  config::AgentEntry entry;
  entry.name = "test";
  entry.description = "desc";
  entry.endpoint.vendor = model::VendorId::kOpenAI;
  entry.endpoint.address = "https://api.test.com";
  entry.endpoint.model = "test-model";
  entry.endpoint.api_key = "secret";

  REQUIRE_NOTHROW(WriteAgentsConfigForTest(tmp.path.string(), entry));

  config::AgentEntry loaded = config::LoadAgentConfig(tmp.path.string());
  REQUIRE(loaded.name == "test");
  REQUIRE(loaded.endpoint.vendor == model::VendorId::kOpenAI);
  REQUIRE(loaded.endpoint.address == "https://api.test.com");
  REQUIRE(loaded.endpoint.api_key == "secret");
}

TEST_CASE("CreateEndpoint creates OllamaEndpoint", "[agent_config]") {
  model::Endpoint cfg;
  cfg.vendor = model::VendorId::kOllama;
  cfg.address = "http://localhost:11434";
  cfg.model = "llama3.2";
  cfg.temperature = 0.5f;
  cfg.system_prompt = "Be helpful.";

  auto mock_http = std::make_shared<MockHttpClient>();
  auto endpoint = llm::CreateEndpoint(cfg, std::move(mock_http));
  REQUIRE(endpoint != nullptr);
}

TEST_CASE("CreateEndpoint creates OpenAIEndpoint", "[agent_config]") {
  model::Endpoint cfg;
  cfg.vendor = model::VendorId::kOpenAI;
  cfg.address = "https://api.openai.com/v1";
  cfg.model = "gpt-4o-mini";
  cfg.api_key = "key";

  auto mock_http = std::make_shared<MockHttpClient>();
  auto endpoint = llm::CreateEndpoint(cfg, std::move(mock_http));
  REQUIRE(endpoint != nullptr);
}

TEST_CASE("ExpandEnvVars warns on undefined variable", "[agent_config]") {
  TempConfigFile tmp;
  std::string json = R"({
        "name": "x",
        "endpoint": {
          "vendor": "ollama", "protocol": "ollama-native",
          "address": "http://localhost:11434",
          "model": "llama3.2",
          "system_prompt": "${UNDEFINED_VAR_FOR_TEST}"
        }
      })";
  tmp.write(json);
  config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  REQUIRE(cfg.endpoint.system_prompt.has_value());
  REQUIRE(cfg.endpoint.system_prompt->empty());
}

TEST_CASE("LoadAgentsConfig reads a thinking level", "[agent_config]") {
  TempConfigFile tmp;
  std::string json = R"({
        "name": "deepseek",
        "endpoint": {
          "vendor": "openai", "protocol": "chat-completions",
          "address": "https://api.deepseek.com/v1",
          "model": "deepseek-reasoner",
          "thinking": "high"
        }
      })";
  tmp.write(json);
  config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  REQUIRE(cfg.endpoint.thinking == ThinkingLevel::kHigh);
}

TEST_CASE("LoadAgentsConfig reads the context window a file names", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({
        "name": "cb",
        "endpoint": {
          "vendor": "tencent", "protocol": "chat-completions",
          "model": "deepseek-v4.1-flash",
          "context_window": 250000
        }
      })");
  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  // A nominal figure a product does not enforce is corrected here, so the file outranks the
  // catalogue: the number is kept as written rather than checked against anything.
  REQUIRE(cfg.endpoint.context_window.has_value());
  REQUIRE(*cfg.endpoint.context_window == 250000);
}

TEST_CASE("An absent context window stays absent", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({"name": "a", "endpoint": {"vendor": "ollama", "protocol": "ollama-native", "model": "m"} })");
  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  // Absent is not zero: absent is what sends the resolver to the vendor's own catalogue, and a
  // zero here would read as "this model holds nothing".
  REQUIRE_FALSE(cfg.endpoint.context_window.has_value());
}

TEST_CASE("LoadAgentsConfig uses defaults for an absent endpoint option", "[agent_config]") {
  TempConfigFile tmp;
  std::string json = R"({
        "name": "chat",
        "endpoint": { "vendor": "ollama", "protocol": "ollama-native", "address": "http://localhost:11434", "model": "qwen" }
      })";
  tmp.write(json);
  config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  REQUIRE(cfg.endpoint.thinking == ThinkingLevel::kServerDefault);
}

TEST_CASE("Agents config writer round-trips a thinking level", "[agent_config]") {
  TempConfigFile tmp;
  config::AgentEntry entry;
  entry.name = "deepseek";
  entry.endpoint.vendor = model::VendorId::kOpenAI;
  entry.endpoint.address = "https://api.deepseek.com/v1";
  entry.endpoint.model = "deepseek-reasoner";
  entry.endpoint.thinking = ThinkingLevel::kMedium;

  REQUIRE_NOTHROW(WriteAgentsConfigForTest(tmp.path.string(), entry));

  config::AgentEntry loaded = config::LoadAgentConfig(tmp.path.string());
  REQUIRE(loaded.endpoint.thinking == ThinkingLevel::kMedium);
}

TEST_CASE("A rendered entry copies the file's own surroundings and expands nothing",
          "[agent_config]") {
  // The raw entry, as the file spells it: `api_key` is a `${VAR}`, not the secret.
  const boost::json::value source = json::parse(R"({
    "name": "source-agent",
    "description": "whatever it says",
    "endpoint": {
      "vendor": "tencent", "protocol": "chat-completions",
      "model": "some-model",
      "api_key": "${SOME_KEY}",
      "temperature": 0.3,
      "max_tokens": 4096,
      "thinking": "high"
    },
    "security": {"sandbox_root": ".", "forbidden_patterns": ["the-change-directory-word"]}
  })");

  model::ModelEntry model{"glm-5.3-flash", {}};
  model.caps.credits = "x0.06 credits";

  const std::string rendered = config::FormatAgentEntry(model, source);

  REQUIRE(rendered.find("\"name\": \"tencent-glm-5.3-flash\"") != std::string::npos);
  REQUIRE(rendered.find("\"model\": \"glm-5.3-flash\"") != std::string::npos);
  // Copied, not resolved: a snippet goes into a file that may be committed.
  REQUIRE(rendered.find("${SOME_KEY}") != std::string::npos);
  REQUIRE(rendered.find("\"max_tokens\": 4096") != std::string::npos);
  REQUIRE(rendered.find("x0.06 credits") != std::string::npos);
  // A double is written plainly, not in the exponent form boost::json picks.
  REQUIRE(rendered.find("\"temperature\": 0.3") != std::string::npos);
  REQUIRE(rendered.find("3E-1") == std::string::npos);
}

TEST_CASE("A rendered entry names a level a reasoning-only model cannot run without",
          "[agent_config]") {
  const boost::json::value source = json::parse(R"({
    "name": "source-agent",
    "endpoint": {"vendor": "tencent", "protocol": "chat-completions", "model": "some-model", "api_key": "${K}"}
  })");

  model::ModelEntry model{"glm-5.1", {}};
  model.caps.only_reasoning = true;
  model.caps.default_effort = "medium";

  const std::string rendered = config::FormatAgentEntry(model, source);
  REQUIRE(rendered.find("\"thinking\": \"medium\"") != std::string::npos);
}

TEST_CASE("A rendered entry leaves a model that does not require a level alone",
          "[agent_config]") {
  const boost::json::value source = json::parse(R"({
    "name": "source-agent",
    "endpoint": {"vendor": "openai", "protocol": "chat-completions", "address": "https://api.deepseek.com/v1", "model": "m"}
  })");

  const std::string rendered = config::FormatAgentEntry(model::ModelEntry{"plain", {}}, source);
  REQUIRE(rendered.find("thinking") == std::string::npos);
  // The vendor's own vendor leaves the model id as the name.
  REQUIRE(rendered.find("\"name\": \"plain\"") != std::string::npos);
}

TEST_CASE("FindRawAgentEntry reads the file as written, not as resolved", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({"name": "a", "endpoint": {"vendor": "tencent", "protocol": "chat-completions", "model": "m1", "api_key": "${KEY_A}"} })");

  const std::optional<boost::json::value> found =
      config::FindRawAgentEntry(tmp.path.string(), "a");
  REQUIRE(found.has_value());
  REQUIRE(boost::json::serialize(*found).find("${KEY_A}") != std::string::npos);

  REQUIRE_FALSE(config::FindRawAgentEntry(tmp.path.string(), "absent").has_value());
}

// What a session will spend on keeping a command's output. The block is per agent, so
// a small local model and a 1M-context cloud model can want different page sizes.
TEST_CASE("A paging block sets the budget a session runs with", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({
        "name": "chat",
        "endpoint": { "vendor": "ollama", "protocol": "ollama-native", "model": "qwen" },
        "paging": { "page_lines": 40, "max_lines": 90, "capture_bytes": 4096,
                    "retain_bytes": 8192, "retain_buffers": 3 }
      })");

  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  const paging::Budget& budget = cfg.paging;

  REQUIRE(budget.page_lines == 40);
  REQUIRE(budget.max_lines == 90);
  REQUIRE(budget.capture_bytes == 4096);
  REQUIRE(budget.retain_bytes == 8192);
  REQUIRE(budget.retain_buffers == 3);
}

// A page is a page: a `page_lines` above `max_lines` would be silently narrowed, and a
// store that retains nothing cannot be paged at all. Both are raised, not refused, so a
// typo in one number does not keep the agent from starting.
TEST_CASE("A paging block that cannot be obeyed is raised to one that can", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({
        "name": "chat",
        "endpoint": { "vendor": "ollama", "protocol": "ollama-native", "model": "qwen" },
        "paging": { "page_lines": 0, "max_lines": 0, "capture_bytes": 1,
                    "retain_bytes": 1, "retain_buffers": 0 }
      })");

  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  const paging::Budget& budget = cfg.paging;

  REQUIRE(budget.page_lines == 1);
  REQUIRE(budget.max_lines == 1);  // raised to page_lines, which was itself raised to 1
  REQUIRE(budget.capture_bytes == 1024);
  REQUIRE(budget.retain_bytes == 1024);
  REQUIRE(budget.retain_buffers == 1);
}

TEST_CASE("An agent with no paging block keeps the default budget", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({ "name": "chat", "endpoint": { "vendor": "ollama", "protocol": "ollama-native", "model": "qwen" } })");

  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  const paging::Budget defaults;

  REQUIRE(cfg.paging.page_lines == defaults.page_lines);
  REQUIRE(cfg.paging.max_lines == defaults.max_lines);
  REQUIRE(cfg.paging.capture_bytes == defaults.capture_bytes);
  REQUIRE(cfg.paging.retain_bytes == defaults.retain_bytes);
  REQUIRE(cfg.paging.retain_buffers == defaults.retain_buffers);
}

// `output` was the block's name before it grew retention as well as page size. A config
// written then must still load: the old key is ignored, not fatal.
TEST_CASE("An output block from an older config is ignored, not fatal", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({
        "name": "chat",
        "endpoint": { "vendor": "ollama", "protocol": "ollama-native", "model": "qwen" },
        "output": { "page_lines": 40 }
      })");

  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());

  REQUIRE(cfg.paging.page_lines == paging::Budget{}.page_lines);
}

TEST_CASE("An endpoint write keeps the file's own spelling of every key it was not asked to change",
          "[agent_config][write]") {
  TempConfigFile tmp;
  tmp.write(R"({
    "name": "a",
    "description": "kept",
    "endpoint": {
      "vendor": "tencent", "protocol": "chat-completions",
      "model": "m",
      "api_key": "$TENCENT_API_KEY",
      "temperature": 0.3
    },
    "delegates": ["b"]
  })");

  config::EndpointUpdate update;
  update.protocol = "ollama-native";
  update.vendor = "ollama";
  update.model = "qwen";
  config::UpdateAgentEndpoint(tmp.path.string(), update);

  std::ifstream in(tmp.path);
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  CHECK(text.find("$TENCENT_API_KEY") != std::string::npos);
  CHECK(text.find("\"description\"") != std::string::npos);
  CHECK(text.find("\"delegates\"") != std::string::npos);

  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  CHECK(cfg.endpoint.vendor == model::VendorId::kOllama);
  CHECK(cfg.endpoint.model == "qwen");
  CHECK(cfg.endpoint.address == model::DefaultHostFor(model::VendorId::kOllama));
}

TEST_CASE("An endpoint write leaves no staged file behind", "[agent_config][write]") {
  TempConfigFile tmp;
  tmp.write(R"({"name": "a", "endpoint": {"vendor": "ollama", "protocol": "ollama-native", "model": "m"}})");

  config::EndpointUpdate update;
  update.protocol = "ollama-native";
  update.vendor = "ollama";
  update.model = "qwen";
  config::UpdateAgentEndpoint(tmp.path.string(), update);

  std::size_t leftovers = 0;
  for (const auto& entry : fs::directory_iterator(fs::path(tmp.path).parent_path())) {
    const std::string name = entry.path().filename().string();
    if (name.starts_with(fs::path(tmp.path).filename().string()) && name.ends_with(".tmp")) ++leftovers;
  }
  CHECK(leftovers == 0);
}

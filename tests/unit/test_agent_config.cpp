// SPDX-License-Identifier: GPL-3.0-only

#include "pu/config/agents.hpp"
#include "config/agent_setup.hpp"
#include "pu/products/model_binding.hpp"
#include "tests/mocks/mock_http_client.hpp"
#include "tests/mocks/test_helpers.hpp"

#include "pu/core/json.hpp"
#include "pu/core/logging.hpp"
#include "pu/llm/llm_provider.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/core/error.hpp"
#include <system_error>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fstream>
#include <filesystem>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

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
  if (entry.security.sandbox_root || entry.security.max_command_length ||
      !entry.security.forbidden_patterns.empty() || !entry.security.approval_patterns.empty()) {
    json::value security = {};
    if (entry.security.sandbox_root) security.as_object()["sandbox_root"] = *entry.security.sandbox_root;
    if (entry.security.max_command_length) {
      security.as_object()["max_command_length"] = *entry.security.max_command_length;
    }
    if (!entry.security.forbidden_patterns.empty()) {
      security.as_object()["forbidden_patterns"] =
          boost::json::value_from(entry.security.forbidden_patterns);
    }
    if (!entry.security.approval_patterns.empty()) {
      security.as_object()["approval_patterns"] =
          boost::json::value_from(entry.security.approval_patterns);
    }
    j.as_object()["security"] = security;
  }

  json::value endpoint = {
      {"product", (entry.model_binding.product == products::ProductId::kOpenAI) ? "openai" : "ollama"},
      {"protocol", std::string(products::ProtocolName(entry.model_binding.protocol))},
      {"address", entry.model_binding.address},
      {"model", entry.model_binding.model},
  };
  if (entry.model_binding.temperature) {
    endpoint.as_object()["temperature"] = *entry.model_binding.temperature;
  }
  if (entry.model_binding.reasoning.effort) {
    endpoint.as_object()["reasoning_effort"] =
        std::string(products::ReasoningEffortName(*entry.model_binding.reasoning.effort));
  }
  if (entry.model_binding.context_window) {
    endpoint.as_object()["context_window"] = *entry.model_binding.context_window;
  }
  j.as_object()["model_binding"] = endpoint;
  if (entry.model_binding.system_prompt)
    j.as_object()["system_prompt"] = *entry.model_binding.system_prompt;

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
  if (!file.is_open()) throw std::system_error{pu::config::errc::invalid_config, "failed to open the config file for writing: " + config_path};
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

TEST_CASE("A one-agent file uses the top-level name and endpoint shape", "[agent_config][single]") {
  TempConfigFile tmp;
  tmp.write(R"({
    "name": "solo",
    "model_binding": { "product": "ollama", "protocol": "ollama-native", "model": "qwen2.5:0.5b", "context_window": 8192 }
  })");

  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  REQUIRE(cfg.name == "solo");
  REQUIRE(cfg.model_binding.product == products::ProductId::kOllama);
  REQUIRE(cfg.model_binding.model == "qwen2.5:0.5b");
  REQUIRE(cfg.model_binding.address.empty());
}

TEST_CASE("delegation is open or closed, and silence is closed", "[agent_config][delegation]") {
  TempConfigFile tmp;
  tmp.write(R"({
    "name": "solo",
    "delegation": "open",
    "model_binding": { "product": "ollama", "protocol": "ollama-native", "model": "qwen2.5:0.5b", "context_window": 8192 }
  })");
  REQUIRE(config::LoadAgentConfig(tmp.path.string()).delegation == "open");

  TempConfigFile silent;
  silent.write(R"({
    "name": "solo",
    "model_binding": { "product": "ollama", "protocol": "ollama-native", "model": "qwen2.5:0.5b", "context_window": 8192 }
  })");
  REQUIRE(config::LoadAgentConfig(silent.path.string()).delegation == "closed");

  TempConfigFile bad;
  bad.write(R"({
    "name": "solo",
    "delegation": "maybe",
    "model_binding": { "product": "ollama", "protocol": "ollama-native", "model": "qwen2.5:0.5b", "context_window": 8192 }
  })");
  REQUIRE_THROWS_WITH(config::LoadAgentConfig(bad.path.string()),
                      Catch::Matchers::ContainsSubstring("'open' or 'closed'"));
}

TEST_CASE("The tools list takes builtin names and mcp.<server>[.<tool>] names",
          "[agent_config][tools]") {
  TempConfigFile tmp;
  tmp.write(R"({
    "name": "solo",
    "tools": ["bash", "mcp.files", "mcp.files.search"],
    "model_binding": { "product": "ollama", "protocol": "ollama-native", "model": "qwen2.5:0.5b", "context_window": 8192 }
  })");

  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  REQUIRE(cfg.tools == std::vector<std::string>{"bash", "mcp.files", "mcp.files.search"});

  TempConfigFile bad;
  for (const char* shape : {"mcp.", "mcp..x", "mcp.srv.", "nope"}) {
    bad.write(std::string(R"({
    "name": "solo",
    "tools": [")") + shape + R"("],
    "model_binding": { "product": "ollama", "protocol": "ollama-native", "model": "qwen2.5:0.5b" }
  })");
    REQUIRE_THROWS_AS(config::LoadAgentConfig(bad.path.string()), std::system_error);
  }
}

TEST_CASE("A single-agent file that does not name itself is refused", "[agent_config][single]") {
  TempConfigFile tmp;
  tmp.write(R"({ "model_binding": { "product": "ollama", "protocol": "ollama-native", "model": "m", "context_window": 8192 } })");

  REQUIRE_THROWS_WITH(config::LoadAgentConfig(tmp.path.string()),
                      Catch::Matchers::ContainsSubstring("must name itself"));
}

TEST_CASE("An endpoint takes the product's own variable for its key", "[agent_config][single]") {
  TempConfigFile tmp;
  tmp.write(R"({
    "name": "solo",
    "model_binding": { "product": "workbuddy", "protocol": "chat-completions", "model": "deepseek-v4.1-flash", "context_window": 8192 }
  })");

  SECTION("set") {
    ScopedEnvVar env("TENCENT_API_KEY", "sk-from-the-environment");
    const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
    REQUIRE(cfg.model_binding.api_key.has_value());
    REQUIRE(*cfg.model_binding.api_key == "sk-from-the-environment");
  }

  SECTION("unset") {
    ScopedEnvVar env("TENCENT_API_KEY", "");
    const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
    REQUIRE(!cfg.model_binding.api_key.has_value());
  }
}

TEST_CASE("A file that names a key is refused, and the refusal names the product's variable",
          "[agent_config][single]") {
  TempConfigFile tmp;
  tmp.write(R"({
    "name": "solo",
    "model_binding": { "product": "workbuddy", "protocol": "chat-completions", "model": "m", "api_key": "${MY_OWN_KEY}" }
  })");

  ScopedEnvVar own("MY_OWN_KEY", "from-the-file");
  ScopedEnvVar product("TENCENT_API_KEY", "from-the-product");

  REQUIRE_THROWS_WITH(config::LoadAgentConfig(tmp.path.string()),
                      Catch::Matchers::ContainsSubstring("TENCENT_API_KEY"));
}

TEST_CASE("The setup writes no key; the product's variable is the key", "[setup]") {
  config::SetupChoice choice;
  choice.product = products::ProductId::kWorkBuddy;
  choice.protocol = products::Protocol::kChatCompletions;
  choice.model = "m";
  ScopedEnvVar env("TENCENT_API_KEY", "sk-from-the-environment");
  REQUIRE_NOTHROW(config::ValidateSetupChoice(choice));
  const std::string rendered = config::RenderSetupConfig(choice);
  const boost::json::value parsed = boost::json::parse(rendered);
  REQUIRE(!parsed.at("model_binding").as_object().contains("api_key"));
}

TEST_CASE("A product that reads a key is refused when its variable is unset", "[setup]") {
  config::SetupChoice choice;
  choice.product = products::ProductId::kWorkBuddy;
  choice.protocol = products::Protocol::kChatCompletions;
  choice.model = "m";
  ScopedEnvVar env("TENCENT_API_KEY", "");
  REQUIRE_THROWS_WITH(config::ValidateSetupChoice(choice),
                      Catch::Matchers::ContainsSubstring("TENCENT_API_KEY"));
}

TEST_CASE("Every product names a key variable, and optional routes take none", "[setup]") {
  for (const products::Product& product : products::Products()) {
    INFO(product.name);
    REQUIRE(!products::ApiKeyEnvFor(product.id).empty());
  }

  const std::vector<std::pair<products::ProductId, products::Protocol>> optional{
      {products::ProductId::kLlamaCpp, products::Protocol::kChatCompletions},
      {products::ProductId::kOllama, products::Protocol::kOllamaNative},
  };
  for (const auto& [id, protocol] : optional) {
    INFO(products::ProductName(id));
    REQUIRE_FALSE(products::RouteKeyRequired(id, protocol));
    config::SetupChoice choice;
    choice.product = id;
    choice.protocol = protocol;
    choice.model = "m";
    REQUIRE_NOTHROW(config::ValidateSetupChoice(choice));
  }

  REQUIRE(products::RouteKeyRequired(products::ProductId::kOllama, products::Protocol::kChatCompletions));

  ScopedEnvVar env("LLAMA_API_KEY", "sk-local");
  config::SetupChoice local;
  local.product = products::ProductId::kLlamaCpp;
  local.protocol = products::Protocol::kChatCompletions;
  local.model = "m";
  REQUIRE(products::ApiKeyEnvFor(products::ProductId::kLlamaCpp) == "LLAMA_API_KEY");
  REQUIRE(!boost::json::parse(config::RenderSetupConfig(local))
               .at("model_binding")
               .as_object()
               .contains("api_key"));
}

TEST_CASE("Ollama cloud requires the key while its local route does not", "[setup]") {
  ScopedEnvVar env("OLLAMA_API_KEY", "");
  config::SetupChoice cloud;
  cloud.product = products::ProductId::kOllama;
  cloud.protocol = products::Protocol::kChatCompletions;
  cloud.model = "m";
  REQUIRE_THROWS_WITH(config::ValidateSetupChoice(cloud),
                      Catch::Matchers::ContainsSubstring("OLLAMA_API_KEY"));
}

TEST_CASE("RenderSetupConfig writes the single-agent form with no key when there is none",
          "[setup]") {
  config::SetupChoice choice;
  choice.product = products::ProductId::kOllama;
  choice.protocol = products::Protocol::kOllamaNative;
  choice.address = "http://localhost:9999";
  choice.model = "qwen2.5:0.5b";
  choice.context_window = 4096;
  choice.agent_name = "default";

  const std::string text = config::RenderSetupConfig(choice);
  const json::value parsed = json::parse(text);

  REQUIRE(text.back() == '\n');
  REQUIRE(!json::HasKey(parsed, "default_agent"));
  REQUIRE(!json::HasKey(parsed, "agents"));
  REQUIRE(boost::json::value_to<std::string>(parsed.at("name")) == "default");
  const auto& endpoint = parsed.at("model_binding").as_object();
  REQUIRE(boost::json::value_to<std::string>(endpoint.at("product")) == "ollama");
  REQUIRE(boost::json::value_to<std::string>(endpoint.at("address")) == "http://localhost:9999");
  REQUIRE(boost::json::value_to<std::string>(endpoint.at("model")) == "qwen2.5:0.5b");
  REQUIRE(endpoint.at("context_window") == 4096);
  REQUIRE(endpoint.find("api_key") == endpoint.end());
}

TEST_CASE("RenderSetupConfig writes the default context window without asking", "[setup]") {
  config::SetupChoice choice;
  choice.product = products::ProductId::kOllama;
  choice.protocol = products::Protocol::kOllamaNative;
  choice.address = "http://localhost:11434";
  choice.model = "qwen2.5:0.5b";
  choice.agent_name = "default";

  const json::value parsed = json::parse(config::RenderSetupConfig(choice));
  REQUIRE(parsed.at("model_binding").at("context_window") == 1048576);
}

TEST_CASE("The refusal names the variable the key would come from", "[setup]") {
  config::SetupChoice choice;
  choice.product = products::ProductId::kOpenAI;
  choice.protocol = products::Protocol::kChatCompletions;
  choice.model = "gpt-4o-mini";

  ScopedEnvVar env("OPENAI_API_KEY", "");
  REQUIRE_THROWS_WITH(config::ValidateSetupChoice(choice),
                      Catch::Matchers::ContainsSubstring("OPENAI_API_KEY"));
}

TEST_CASE("A choice with no model is refused", "[setup]") {
  config::SetupChoice choice;
  choice.product = products::ProductId::kOllama;
  choice.model = "   ";

  REQUIRE_THROWS_WITH(config::ValidateSetupChoice(choice),
                      Catch::Matchers::ContainsSubstring("needs a model"));
}

TEST_CASE("A choice with no agent name is refused", "[setup]") {
  config::SetupChoice choice;
  choice.product = products::ProductId::kOllama;
  choice.model = "m";
  choice.agent_name = " ";

  REQUIRE_THROWS_WITH(config::ValidateSetupChoice(choice),
                      Catch::Matchers::ContainsSubstring("needs a name"));
}

TEST_CASE("WriteSetupConfig refuses to overwrite a file that is already there", "[setup]") {
  const fs::path workspace = UniqueTempPath("pu_setup_ws");
  std::error_code ec;
  fs::create_directories(workspace / ".pu");
  {
    std::ofstream file(workspace / ".pu" / "agents.json", std::ios::trunc);
    file << R"({ "name": "kept", "model_binding": { "product": "ollama", "protocol": "ollama-native", "model": "m", "context_window": 8192 } })";
  }

  config::SetupChoice choice;
  choice.product = products::ProductId::kOllama;
  choice.protocol = products::Protocol::kOllamaNative;
  choice.address = "http://localhost:11434";
  choice.model = "other";
  choice.context_window = 8192;

  REQUIRE_THROWS_WITH(config::WriteSetupConfig(choice, workspace.string()),
                      Catch::Matchers::ContainsSubstring("already there"));
  const config::AgentEntry kept =
      config::LoadAgentConfig((workspace / ".pu" / "agents.json").string());
  REQUIRE(kept.model_binding.model == "m");

  fs::remove_all(workspace, ec);
}

TEST_CASE("LoadAgentsConfig parses valid JSON", "[agent_config]") {
  TempConfigFile tmp;
  std::string json = R"({
        "name": "chat",
        "description": "Local Chat",
        "model_binding": {
          "product": "ollama", "protocol": "ollama-native",
          "address": "http://localhost:11434",
          "model": "qwen3.5:4b",
          "temperature": 0.7,
          "context_window": 8192
        },
        "security": {
          "sandbox_root": "/tmp"
        }
      })";
  tmp.write(json);

  {
    config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());

    REQUIRE(cfg.name == "chat");
    REQUIRE(cfg.model_binding.product == products::ProductId::kOllama);
    REQUIRE(cfg.model_binding.model == "qwen3.5:4b");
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

TEST_CASE("An endpoint may leave out the address its product supplies", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({
        "name": "chat",
        "model_binding": { "product": "ollama", "protocol": "ollama-native", "model": "qwen", "context_window": 8192 }
      })");

  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());

  REQUIRE(cfg.model_binding.address.empty());
}

TEST_CASE("An endpoint without a model is still refused", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({ "name": "chat", "model_binding": { "product": "ollama", "protocol": "ollama-native" } })");

  REQUIRE_THROWS_AS(config::LoadAgentConfig(tmp.path.string()), std::runtime_error);
}

TEST_CASE("An endpoint naming no product is refused, and says which field is missing",
          "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({ "name": "chat", "model_binding": { "address": "http://localhost", "model": "x" } })");

  try {
    (void)config::LoadAgentConfig(tmp.path.string());
    FAIL("an endpoint with no product was accepted");
  } catch (const std::exception& e) {
    REQUIRE(std::string(e.what()).find("Missing product") != std::string::npos);
    REQUIRE(std::string(e.what()).find("ollama") != std::string::npos);
  }
}

TEST_CASE("Agents config writer produces valid JSON", "[agent_config]") {
  TempConfigFile tmp;
  config::AgentEntry entry;
  entry.name = "test";
  entry.description = "desc";
  entry.model_binding.product = products::ProductId::kOpenAI;
  entry.model_binding.protocol = products::Protocol::kChatCompletions;
  entry.model_binding.address = "https://api.test.com";
  entry.model_binding.model = "test-model";
  entry.model_binding.context_window = 8192;

  ScopedEnvVar env("OPENAI_API_KEY", "secret");

  REQUIRE_NOTHROW(WriteAgentsConfigForTest(tmp.path.string(), entry));

  config::AgentEntry loaded = config::LoadAgentConfig(tmp.path.string());
  REQUIRE(loaded.name == "test");
  REQUIRE(loaded.model_binding.product == products::ProductId::kOpenAI);
  REQUIRE(loaded.model_binding.address == "https://api.test.com");
  REQUIRE(loaded.model_binding.api_key == "secret");
}

TEST_CASE("ComposeSystemPrompt folds identity into an agent's prompt", "[agent_config]") {
  config::AgentEntry agent;
  agent.name = "review";
  agent.description = "Reviews a diff and reports what is wrong with it";
  agent.model_binding.system_prompt = "be brief";

  const std::string prompt = config::ComposeSystemPrompt(agent);
  REQUIRE(prompt.find("be brief") == 0);
  REQUIRE(prompt.find("=== Identity ===\n") != std::string::npos);
  REQUIRE(prompt.find("Agent: review\n") != std::string::npos);
  REQUIRE(prompt.find("Role: Reviews a diff") != std::string::npos);
}

TEST_CASE("ComposeSystemPrompt leaves a bare agent's prompt alone", "[agent_config]") {
  config::AgentEntry agent;
  agent.model_binding.system_prompt = "be brief";
  REQUIRE(config::ComposeSystemPrompt(agent) == "be brief");
}

TEST_CASE("CreateProvider creates OllamaEndpoint", "[agent_config]") {
  products::ModelBinding cfg;
  cfg.product = products::ProductId::kOllama;
  cfg.protocol = products::Protocol::kOllamaNative;
  cfg.address = "http://localhost:11434";
  cfg.model = "llama3.2";
  cfg.temperature = 0.5f;
  cfg.system_prompt = "Be helpful.";

  auto mock_http = std::make_shared<MockHttpClient>();
  auto endpoint = llm::CreateProvider(cfg, std::move(mock_http));
  REQUIRE(endpoint != nullptr);
}

TEST_CASE("CreateProvider creates OpenAIEndpoint", "[agent_config]") {
  products::ModelBinding cfg;
  cfg.product = products::ProductId::kOpenAI;
  cfg.protocol = products::Protocol::kChatCompletions;
  cfg.address = "https://api.openai.com/v1";
  cfg.model = "gpt-4o-mini";
  cfg.api_key = "key";

  auto mock_http = std::make_shared<MockHttpClient>();
  auto endpoint = llm::CreateProvider(cfg, std::move(mock_http));
  REQUIRE(endpoint != nullptr);
}

TEST_CASE("ExpandEnvVars warns on undefined variable", "[agent_config]") {
  TempConfigFile tmp;
  std::string json = R"({
        "name": "x",
        "system_prompt": "${UNDEFINED_VAR_FOR_TEST}",
        "model_binding": {
          "product": "ollama", "protocol": "ollama-native",
          "address": "http://localhost:11434",
          "model": "llama3.2",
          "context_window": 8192
        }
      })";
  tmp.write(json);
  config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  REQUIRE(cfg.model_binding.system_prompt.has_value());
  REQUIRE(cfg.model_binding.system_prompt->empty());
}

TEST_CASE("LoadAgentsConfig reads a reasoning effort", "[agent_config]") {
  TempConfigFile tmp;
  std::string json = R"({
        "name": "deepseek",
        "model_binding": {
          "product": "openai", "protocol": "chat-completions",
          "address": "https://api.deepseek.com/v1",
          "model": "deepseek-reasoner",
          "context_window": 8192,
          "reasoning_effort": "high"
        }
      })";
  tmp.write(json);
  config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  REQUIRE(cfg.model_binding.reasoning.effort == products::ReasoningEffort::kHigh);
}

TEST_CASE("A top-level system prompt becomes the endpoint's prompt", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({
        "name": "chat",
        "system_prompt": "be brief",
        "model_binding": {
          "product": "ollama", "protocol": "ollama-native", "model": "qwen",
          "context_window": 8192
        }
      })");

  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  REQUIRE(cfg.model_binding.system_prompt.has_value());
  REQUIRE(*cfg.model_binding.system_prompt == "be brief");
}

TEST_CASE("A nested system prompt is refused", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({
        "name": "chat",
        "model_binding": {
          "product": "ollama", "protocol": "ollama-native", "model": "qwen",
          "context_window": 8192,
          "system_prompt": "not here"
        }
      })");

  REQUIRE_THROWS_WITH(config::LoadAgentConfig(tmp.path.string()),
                      Catch::Matchers::ContainsSubstring("'system_prompt' belongs at the agent level"));
}

TEST_CASE("An unknown reasoning effort is refused", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({
        "name": "chat",
        "model_binding": {
          "product": "openai", "protocol": "chat-completions",
          "address": "https://api.openai.com/v1",
          "model": "gpt-4.1",
          "context_window": 8192,
          "reasoning_effort": "default"
        }
      })");

  REQUIRE_THROWS_WITH(config::LoadAgentConfig(tmp.path.string()),
                      Catch::Matchers::ContainsSubstring("Unknown reasoning effort"));
}

TEST_CASE("LoadAgentsConfig reads the context window a file names", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({
        "name": "cb",
        "model_binding": {
          "product": "workbuddy", "protocol": "chat-completions",
          "model": "deepseek-v4.1-flash",
          "context_window": 250000
        }
      })");
  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  REQUIRE(cfg.model_binding.context_window.has_value());
  REQUIRE(*cfg.model_binding.context_window == 250000);
}

TEST_CASE("A missing context window is refused", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({"name": "a", "model_binding": {"product": "ollama", "protocol": "ollama-native", "model": "m"} })");
  REQUIRE_THROWS_WITH(config::LoadAgentConfig(tmp.path.string()),
                      Catch::Matchers::ContainsSubstring("Missing context_window in model_binding"));
}

TEST_CASE("LoadAgentsConfig uses defaults for an absent endpoint option", "[agent_config]") {
  TempConfigFile tmp;
  std::string json = R"({
        "name": "chat",
        "model_binding": { "product": "ollama", "protocol": "ollama-native", "address": "http://localhost:11434", "model": "qwen", "context_window": 8192 }
      })";
  tmp.write(json);
  config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  REQUIRE_FALSE(cfg.model_binding.reasoning.effort.has_value());
}

TEST_CASE("Agents config writer round-trips a reasoning effort", "[agent_config]") {
  TempConfigFile tmp;
  config::AgentEntry entry;
  entry.name = "deepseek";
  entry.model_binding.product = products::ProductId::kOpenAI;
  entry.model_binding.address = "https://api.deepseek.com/v1";
  entry.model_binding.protocol = products::Protocol::kChatCompletions;
  entry.model_binding.model = "deepseek-reasoner";
  entry.model_binding.context_window = 8192;
  entry.model_binding.reasoning.effort = products::ReasoningEffort::kMedium;

  REQUIRE_NOTHROW(WriteAgentsConfigForTest(tmp.path.string(), entry));

  config::AgentEntry loaded = config::LoadAgentConfig(tmp.path.string());
  REQUIRE(loaded.model_binding.reasoning.effort == products::ReasoningEffort::kMedium);
}

TEST_CASE("A rendered entry copies the file's own surroundings and expands nothing",
          "[agent_config]") {
  const boost::json::value source = json::parse(R"({
    "name": "source-agent",
    "description": "whatever it says",
    "model_binding": {
      "product": "workbuddy", "protocol": "chat-completions",
      "model": "some-model",
      "temperature": 0.3,
      "max_tokens": 4096,
      "reasoning_effort": "high"
    },
    "security": {"sandbox_root": ".", "forbidden_patterns": ["the-change-directory-word"]}
  })");

  products::ModelEntry model{"glm-5.3-flash", {}};
  model.caps.credits = "x0.06 credits";

  const std::string rendered = config::FormatAgentEntry(model, source);

  REQUIRE(rendered.find("\"name\": \"workbuddy-glm-5.3-flash\"") != std::string::npos);
  REQUIRE(rendered.find("\"model\": \"glm-5.3-flash\"") != std::string::npos);
  REQUIRE(rendered.find("api_key") == std::string::npos);
  REQUIRE(rendered.find("\"max_tokens\": 4096") != std::string::npos);
  REQUIRE(rendered.find("x0.06 credits") != std::string::npos);
  REQUIRE(rendered.find("\"temperature\": 0.3") != std::string::npos);
  REQUIRE(rendered.find("3E-1") == std::string::npos);
}

TEST_CASE("A rendered entry names a level a reasoning-only model cannot run without",
          "[agent_config]") {
  const boost::json::value source = json::parse(R"({
    "name": "source-agent",
    "model_binding": {"product": "workbuddy", "protocol": "chat-completions", "model": "some-model"}
  })");

  products::ModelEntry model{"glm-5.1", {}};
  model.caps.reasoning = products::ReasoningSupport{
      {products::ReasoningEffort::kLow, products::ReasoningEffort::kMedium,
       products::ReasoningEffort::kHigh},
      std::nullopt,
      false,
      true,
  };

  const std::string rendered = config::FormatAgentEntry(model, source);
  REQUIRE(rendered.find("\"reasoning_effort\": \"high\"") != std::string::npos);
}

TEST_CASE("A rendered entry leaves a model that does not require a level alone",
          "[agent_config]") {
  const boost::json::value source = json::parse(R"({
    "name": "source-agent",
    "model_binding": {"product": "openai", "protocol": "chat-completions", "address": "https://api.deepseek.com/v1", "model": "m"}
  })");

  const std::string rendered = config::FormatAgentEntry(products::ModelEntry{"plain", {}}, source);
  REQUIRE(rendered.find("reasoning_effort") == std::string::npos);
  REQUIRE(rendered.find("\"name\": \"plain\"") != std::string::npos);
}

TEST_CASE("FindRawAgentEntry reads the file as written, not as resolved", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({"name": "a", "model_binding": {"product": "workbuddy", "protocol": "chat-completions", "model": "m1", "address": "${HOST}"} })");

  const std::optional<boost::json::value> found =
      config::FindRawAgentEntry(tmp.path.string(), "a");
  REQUIRE(found.has_value());
  REQUIRE(boost::json::serialize(*found).find("${HOST}") != std::string::npos);

  REQUIRE_FALSE(config::FindRawAgentEntry(tmp.path.string(), "absent").has_value());
}

TEST_CASE("A paging block sets the budget a session runs with", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({
        "name": "chat",
        "model_binding": { "product": "ollama", "protocol": "ollama-native", "model": "qwen", "context_window": 8192 },
        "paging": { "page_lines": 40, "max_lines": 90, "capture_bytes": 4096,
                    "retain_bytes": 8192, "retain_buffers": 3 }
      })");

  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  const PagerBudget& budget = cfg.paging;

  REQUIRE(budget.page_lines == 40);
  REQUIRE(budget.max_lines == 90);
  REQUIRE(budget.capture_bytes == 4096);
  REQUIRE(budget.retain_bytes == 8192);
  REQUIRE(budget.retain_buffers == 3);
}

TEST_CASE("A paging block that cannot be obeyed is raised to one that can", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({
        "name": "chat",
        "model_binding": { "product": "ollama", "protocol": "ollama-native", "model": "qwen", "context_window": 8192 },
        "paging": { "page_lines": 0, "max_lines": 0, "capture_bytes": 1,
                    "retain_bytes": 1, "retain_buffers": 0 }
      })");

  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  const PagerBudget& budget = cfg.paging;

  REQUIRE(budget.page_lines == 1);
  REQUIRE(budget.max_lines == 1);  // raised to page_lines, which was itself raised to 1
  REQUIRE(budget.capture_bytes == 1024);
  REQUIRE(budget.retain_bytes == 1024);
  REQUIRE(budget.retain_buffers == 1);
}

TEST_CASE("An agent with no paging block keeps the default budget", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({ "name": "chat", "model_binding": { "product": "ollama", "protocol": "ollama-native", "model": "qwen", "context_window": 8192 } })");

  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  const PagerBudget defaults;
  const PayloadBudget payload_defaults;

  REQUIRE(cfg.paging.page_lines == defaults.page_lines);
  REQUIRE(cfg.paging.max_lines == defaults.max_lines);
  REQUIRE(cfg.paging.capture_bytes == defaults.capture_bytes);
  REQUIRE(cfg.paging.retain_bytes == defaults.retain_bytes);
  REQUIRE(cfg.paging.retain_buffers == defaults.retain_buffers);
  REQUIRE(cfg.payloads.retain_payload_bytes == payload_defaults.retain_payload_bytes);
  REQUIRE(cfg.payloads.max_image_bytes == payload_defaults.max_image_bytes);
  REQUIRE(cfg.payloads.max_audio_bytes == payload_defaults.max_audio_bytes);
  REQUIRE(cfg.payloads.max_payload_bytes == payload_defaults.max_payload_bytes);
}

TEST_CASE("A payloads block reader and floors", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({
        "name": "chat",
        "model_binding": { "product": "ollama", "protocol": "ollama-native", "model": "qwen", "context_window": 8192 },
        "payloads": { "retain_payload_bytes": 2048, "max_image_bytes": 1,
                      "max_audio_bytes": 4096, "max_payload_bytes": 0 }
      })");

  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  REQUIRE(cfg.payloads.retain_payload_bytes == 2048);
  REQUIRE(cfg.payloads.max_image_bytes == 1024);
  REQUIRE(cfg.payloads.max_audio_bytes == 4096);
  REQUIRE(cfg.payloads.max_payload_bytes == 1024);
}

TEST_CASE("An unknown agent field is refused", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({
        "name": "chat",
        "model_binding": { "product": "ollama", "protocol": "ollama-native", "model": "qwen" },
        "output": { "page_lines": 40 }
      })");

  REQUIRE_THROWS_WITH(config::LoadAgentConfig(tmp.path.string()),
                      Catch::Matchers::ContainsSubstring("field 'output' is not read by this build"));
}

TEST_CASE("persona is refused as an unknown agent field", "[agent_config]") {
  TempConfigFile tmp;
  tmp.write(R"({
        "name": "chat",
        "model_binding": { "product": "ollama", "protocol": "ollama-native", "model": "qwen", "context_window": 8192 },
        "persona": "persona.md"
      })");

  REQUIRE_THROWS_WITH(config::LoadAgentConfig(tmp.path.string()),
                      Catch::Matchers::ContainsSubstring("field 'persona' is not read by this build"));
}

TEST_CASE("An endpoint write keeps the file's own spelling of every key it was not asked to change",
          "[agent_config][write]") {
  TempConfigFile tmp;
  tmp.write(R"({
    "name": "a",
    "description": "kept",
    "system_prompt": "kept as written",
    "model_binding": {
      "product": "workbuddy", "protocol": "chat-completions",
      "model": "m",
      "temperature": 0.3,
      "context_window": 8192
    },
    "delegates": ["b"]
  })");

  config::ModelBindingUpdate update;
  update.protocol = "ollama-native";
  update.product = "ollama";
  update.model = "qwen";
  config::UpdateAgentModelBinding(tmp.path.string(), update);

  std::ifstream in(tmp.path);
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  CHECK(text.find("kept as written") != std::string::npos);
  CHECK(text.find("\"description\"") != std::string::npos);
  CHECK(text.find("\"delegates\"") != std::string::npos);

  const config::AgentEntry cfg = config::LoadAgentConfig(tmp.path.string());
  CHECK(cfg.model_binding.product == products::ProductId::kOllama);
  CHECK(cfg.model_binding.model == "qwen");
  CHECK(cfg.model_binding.address.empty());
  CHECK(cfg.model_binding.context_window.has_value());
}

TEST_CASE("A voice input write keeps environment placeholders and api_key spelled as written",
          "[agent_config][write]") {
  TempConfigFile tmp;
  tmp.write(R"({
    "name": "a",
    "model_binding": {"product": "ollama", "protocol": "ollama-native", "model": "m", "context_window": 8192},
    "transcription": {
      "address": "${VOICE_HOST}",
      "path": "/audio/transcriptions",
      "model": "whisper-1",
      "api_key": "${AUDIO_API_KEY}"
    }
  })");

  ScopedEnvVar voice_host("VOICE_HOST", "http://127.0.0.1:9931/v1");
  ScopedEnvVar audio_key("AUDIO_API_KEY", "secret-audio-key");
  const config::AgentEntry resolved = config::LoadAgentConfig(tmp.path.string());
  REQUIRE(resolved.transcription.address == "http://127.0.0.1:9931/v1");
  REQUIRE(resolved.transcription.api_key == "secret-audio-key");

  config::UpdateAgentTranscription(tmp.path.string(), config::TranscriptionPatch{
                                                          .address = "${VOICE_HOST}",
                                                          .path = "/v1/audio/transcriptions",
                                                          .model = "whisper-1",
                                                      });

  std::ifstream in(tmp.path);
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  const boost::json::value root = boost::json::parse(text);
  const boost::json::object& voice = root.at("transcription").as_object();
  CHECK(voice.at("address") == "${VOICE_HOST}");
  CHECK(voice.at("path") == "/v1/audio/transcriptions");
  CHECK(voice.at("model") == "whisper-1");
  CHECK(voice.at("api_key") == "${AUDIO_API_KEY}");
  CHECK(text.find("secret-audio-key") == std::string::npos);
}

TEST_CASE("An endpoint write leaves no staged file behind", "[agent_config][write]") {
  TempConfigFile tmp;
  tmp.write(R"({"name": "a", "model_binding": {"product": "ollama", "protocol": "ollama-native", "model": "m", "context_window": 8192}})");

  config::ModelBindingUpdate update;
  update.protocol = "ollama-native";
  update.product = "ollama";
  update.model = "qwen";
  config::UpdateAgentModelBinding(tmp.path.string(), update);

  std::size_t leftovers = 0;
  for (const auto& entry : fs::directory_iterator(fs::path(tmp.path).parent_path())) {
    const std::string name = entry.path().filename().string();
    if (name.starts_with(fs::path(tmp.path).filename().string()) && name.ends_with(".tmp")) ++leftovers;
  }
  CHECK(leftovers == 0);
}

#ifdef _WIN32
TEST_CASE("A Windows endpoint write names the operating system's reason", "[agent_config][write]") {
  TempConfigFile tmp;
  tmp.write(R"({"name": "a", "model_binding": {"product": "ollama", "protocol": "ollama-native", "model": "m", "context_window": 8192}})");

  HANDLE held = ::CreateFileW(tmp.path.wstring().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  REQUIRE(held != INVALID_HANDLE_VALUE);

  config::ModelBindingUpdate update;
  update.protocol = "ollama-native";
  update.product = "ollama";
  update.model = "qwen";
  try {
    config::UpdateAgentModelBinding(tmp.path.string(), update);
    FAIL("the held file should prevent replacement");
  } catch (const std::system_error& error) {
    CHECK_THAT(error.what(), Catch::Matchers::ContainsSubstring("cannot replace"));
    CHECK_THAT(error.what(), Catch::Matchers::ContainsSubstring(": "));
  }
  ::CloseHandle(held);
}
#endif

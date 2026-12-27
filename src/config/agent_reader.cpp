// SPDX-License-Identifier: GPL-3.0-only
#include "config/agent_reader.hpp"

#include "pu/config/error.hpp"
#include "pu/products/product.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <regex>
#include <set>
#include <string>
#include <system_error>
#include <vector>

namespace pu::config {
namespace {

const std::set<std::string> kAgentKeys{"name",          "description", "model_binding",
                                       "transcription", "web_search",  "security",
                                       "paging",        "mcp_servers", "delegates",
                                       "tools",         "system_prompt", "serve",
                                       "delegation"};
const std::set<std::string> kSecurityKeys{"sandbox_root", "max_command_length",
                                          "forbidden_patterns", "approval_patterns"};
const std::set<std::string> kPagingKeys{"page_lines",
                                        "max_lines",
                                        "page_bytes",
                                        "capture_bytes",
                                        "retain_bytes",
                                        "retain_buffers",
                                        "retain_payload_bytes",
                                        "max_payload_bytes",
                                        "max_image_bytes",
                                        "max_audio_bytes"};
const std::set<std::string> kMcpServerKeys{"name", "command", "args", "url", "headers",
                                           "timeout_ms"};

[[noreturn]] void Invalid(const std::string& path, const std::string& message) {
  throw std::system_error{config::errc::invalid_config, path + ": " + message};
}

void RequireKnownKeys(const boost::json::object& object, const std::set<std::string>& known,
                      const std::string& path) {
  for (const auto& [key, value] : object) {
    (void)value;
    if (known.count(std::string(key)) == 0) {
      Invalid(path, "field '" + std::string(key) + "' is not read by this build");
    }
  }
}

std::vector<std::string> StringList(const json::value& value, boost::json::string_view key,
                                    const std::string& path) {
  std::vector<std::string> entries;
  for (const auto& item : json::ValueOrDefault<boost::json::array>(value, key, {})) {
    if (!item.is_string()) Invalid(path + "." + std::string(key), "expected an array of strings");
    entries.push_back(boost::json::value_to<std::string>(item));
  }
  return entries;
}

SecurityPolicy ReadSecurityPolicy(const json::value& value, const std::string& path) {
  if (!value.is_object()) Invalid(path, "expected an object");
  RequireKnownKeys(value.as_object(), kSecurityKeys, path);
  SecurityPolicy policy;
  policy.sandbox_root =
      json::ValueOrDefault<std::string>(value, "sandbox_root", policy.sandbox_root);
  policy.max_command_length =
      json::ValueOrDefault<std::size_t>(value, "max_command_length", policy.max_command_length);
  policy.forbidden_patterns = StringList(value, "forbidden_patterns", path);
  policy.approval_patterns = StringList(value, "approval_patterns", path);
  return policy;
}

Budget ReadPaging(const json::value& value, const std::string& path) {
  if (!value.is_object()) Invalid(path, "expected an object");
  RequireKnownKeys(value.as_object(), kPagingKeys, path);
  Budget budget;
  budget.page_lines = json::ValueOrDefault<std::size_t>(value, "page_lines", budget.page_lines);
  budget.max_lines = json::ValueOrDefault<std::size_t>(value, "max_lines", budget.max_lines);
  budget.page_bytes = json::ValueOrDefault<std::size_t>(value, "page_bytes", budget.page_bytes);
  budget.capture_bytes =
      json::ValueOrDefault<std::size_t>(value, "capture_bytes", budget.capture_bytes);
  budget.retain_bytes =
      json::ValueOrDefault<std::size_t>(value, "retain_bytes", budget.retain_bytes);
  budget.retain_buffers =
      json::ValueOrDefault<std::size_t>(value, "retain_buffers", budget.retain_buffers);
  budget.retain_payload_bytes = json::ValueOrDefault<std::size_t>(
      value, "retain_payload_bytes", budget.retain_payload_bytes);
  budget.max_payload_bytes =
      json::ValueOrDefault<std::size_t>(value, "max_payload_bytes", budget.max_payload_bytes);
  budget.max_image_bytes =
      json::ValueOrDefault<std::size_t>(value, "max_image_bytes", budget.max_image_bytes);
  budget.max_audio_bytes =
      json::ValueOrDefault<std::size_t>(value, "max_audio_bytes", budget.max_audio_bytes);

  budget.page_lines = std::max<std::size_t>(1, budget.page_lines);
  budget.max_lines = std::max(budget.page_lines, budget.max_lines);
  budget.page_bytes = std::max<std::size_t>(1024, budget.page_bytes);
  budget.capture_bytes = std::max<std::size_t>(1024, budget.capture_bytes);
  budget.retain_bytes = std::max<std::size_t>(1024, budget.retain_bytes);
  budget.retain_buffers = std::max<std::size_t>(1, budget.retain_buffers);
  budget.retain_payload_bytes = std::max<std::size_t>(1024, budget.retain_payload_bytes);
  budget.max_payload_bytes = std::max<std::size_t>(1024, budget.max_payload_bytes);
  budget.max_image_bytes = std::max<std::size_t>(1024, budget.max_image_bytes);
  budget.max_audio_bytes = std::max<std::size_t>(1024, budget.max_audio_bytes);
  return budget;
}

TranscriptionConfig ReadTranscription(const json::value& value, const std::string& path) {
  if (!value.is_object()) Invalid(path, "expected an object");
  RequireKnownKeys(value.as_object(), {"address", "path", "model", "api_key"}, path);
  TranscriptionConfig config;
  config.address = ExpandEnvironment(json::ValueOrDefault<std::string>(value, "address", ""));
  config.path = ExpandEnvironment(json::ValueOrDefault<std::string>(value, "path", ""));
  config.model = json::ValueOrDefault<std::string>(value, "model", "");
  config.api_key = ExpandEnvironment(json::ValueOrDefault<std::string>(value, "api_key", ""));
  return config;
}

WebSearchConfig ReadWebSearch(const json::value& value, const std::string& path) {
  if (!value.is_object()) Invalid(path, "expected an object");
  RequireKnownKeys(value.as_object(), {"address", "path", "api_key"}, path);
  WebSearchConfig config;
  config.address = ExpandEnvironment(json::ValueOrDefault<std::string>(value, "address", ""));
  config.path = ExpandEnvironment(json::ValueOrDefault<std::string>(value, "path", "/agenttool/v1/search"));
  config.api_key = ExpandEnvironment(json::ValueOrDefault<std::string>(value, "api_key", ""));
  return config;
}

products::ModelBinding ReadModelBinding(const json::value& value, const std::string& path) {
  (void)path;
  products::ModelBinding binding;
  products::ReadModelBindingFields(binding, value);
  binding.address = ExpandEnvironment(binding.address);
  binding.model = ExpandEnvironment(binding.model);
  binding.api_key = products::ApiKeyFromEnvironment(binding.product);
  if (binding.speech_address) binding.speech_address = ExpandEnvironment(*binding.speech_address);
  if (binding.speech_voice) binding.speech_voice = ExpandEnvironment(*binding.speech_voice);
  return binding;
}

std::vector<McpServerConfig> ReadMcpServers(const json::value& value, const std::string& path) {
  std::vector<McpServerConfig> servers;
  if (!value.is_array()) Invalid(path, "expected an array");
  for (std::size_t i = 0; i < value.as_array().size(); ++i) {
    const auto& item = value.as_array()[i];
    const std::string item_path = path + "[" + std::to_string(i) + "]";
    if (!item.is_object()) Invalid(item_path, "expected an object");
    RequireKnownKeys(item.as_object(), kMcpServerKeys, item_path);
    McpServerConfig server;
    server.name = json::ValueOrDefault<std::string>(item, "name", "");
    server.command = json::ValueOrDefault<std::string>(item, "command", "");
    if (json::HasKey(item, "args") && item.at("args").is_array()) {
      for (const auto& arg : item.at("args").as_array()) {
        if (!arg.is_string()) Invalid(item_path + ".args", "expected an array of strings");
        server.args.push_back(boost::json::value_to<std::string>(arg));
      }
    }
    if (json::HasKey(item, "url") && item.at("url").is_string())
      server.url = ExpandEnvironment(boost::json::value_to<std::string>(item.at("url")));
    if (json::HasKey(item, "headers") && item.at("headers").is_object()) {
      for (const auto& header : item.at("headers").as_object()) {
        if (!header.value().is_string())
          Invalid(item_path + ".headers." + std::string(header.key()), "expected a string");
        server.headers[std::string(header.key())] =
            ExpandEnvironment(boost::json::value_to<std::string>(header.value()));
      }
    }
    server.timeout_ms = json::ValueOrDefault<int>(item, "timeout_ms", server.timeout_ms);
    if (server.timeout_ms <= 0) {
      spdlog::warn("MCP server '{}' asked for timeout_ms={}; using the default", server.name,
                   server.timeout_ms);
      server.timeout_ms = McpServerConfig{}.timeout_ms;
    }
    if (!server.name.empty() && (!server.command.empty() || !server.url.empty()))
      servers.push_back(std::move(server));
    else
      spdlog::warn("Skipping MCP server entry with missing name, command, or url");
  }
  return servers;
}

}  // namespace

std::string ExpandEnvironment(const std::string& input) {
  static const std::regex environment_pattern(R"(\$\{([^}]+)\})");
  std::string result = input;
  std::smatch match;
  while (std::regex_search(result, match, environment_pattern)) {
    const char* value = std::getenv(match[1].str().c_str());
    const std::string replacement = value ? value : "";
    if (!value) spdlog::warn("Environment variable not set: {}", match[1].str());
    result.replace(match.position(0), match.length(0), replacement);
  }
  return result;
}

AgentEntry ReadAgentEntry(const json::value& value) {
  const std::string root = "agents.json";
  if (!value.is_object()) Invalid(root, "expected an object");
  RequireKnownKeys(value.as_object(), kAgentKeys, root);

  AgentEntry entry;
  entry.name = json::ValueOrDefault<std::string>(value, "name", "");
  entry.description = json::ValueOrDefault<std::string>(value, "description", "");
  if (!json::HasKey(value, "model_binding") || !value.at("model_binding").is_object())
    Invalid(root + ".model_binding", "required object");
  entry.model_binding = ReadModelBinding(value.at("model_binding"), root + ".model_binding");
  if (entry.model_binding.address.empty())
    entry.model_binding.address = products::DefaultAddressFor(entry.model_binding.product,
                                                          entry.model_binding.protocol);
  if (entry.model_binding.model.empty())
    Invalid(root + ".model_binding.model", "required string");

  if (json::HasKey(value, "system_prompt")) {
    if (!value.at("system_prompt").is_string())
      Invalid(root + ".system_prompt", "expected a string");
    entry.model_binding.system_prompt =
        ExpandEnvironment(boost::json::value_to<std::string>(value.at("system_prompt")));
  }
  if (json::HasKey(value, "transcription"))
    entry.transcription = ReadTranscription(value.at("transcription"), root + ".transcription");
  if (json::HasKey(value, "web_search"))
    entry.web_search = ReadWebSearch(value.at("web_search"), root + ".web_search");
  if (json::HasKey(value, "security"))
    entry.security = ReadSecurityPolicy(value.at("security"), root + ".security");
  if (json::HasKey(value, "paging"))
    entry.paging = ReadPaging(value.at("paging"), root + ".paging");
  if (json::HasKey(value, "mcp_servers"))
    entry.mcp_servers = ReadMcpServers(value.at("mcp_servers"), root + ".mcp_servers");

  if (json::HasKey(value, "delegates")) {
    const json::value& list = value.at("delegates");
    if (!list.is_array()) Invalid(root + ".delegates", "expected an array of strings");
    for (const auto& item : list.as_array()) {
      if (!item.is_string()) Invalid(root + ".delegates", "expected an array of strings");
      entry.delegates.push_back(boost::json::value_to<std::string>(item));
    }
  }
  if (json::HasKey(value, "delegation")) {
    if (!value.at("delegation").is_string()) Invalid(root + ".delegation", "expected a string");
    const std::string stance = boost::json::value_to<std::string>(value.at("delegation"));
    if (stance != "open" && stance != "closed")
      Invalid(root + ".delegation", "expected 'open' or 'closed'");
    entry.delegation = stance;
  }
  if (json::HasKey(value, "tools")) {
    const json::value& list = value.at("tools");
    if (!list.is_array()) Invalid(root + ".tools", "expected an array of strings");
    const auto& known = BuiltinToolNames();
    for (const auto& item : list.as_array()) {
      if (!item.is_string()) Invalid(root + ".tools", "expected an array of strings");
      const std::string name = boost::json::value_to<std::string>(item);
      if (name.rfind("mcp.", 0) == 0) {
        const std::string rest = name.substr(4);
        if (rest.empty() || rest.front() == '.' || rest.back() == '.')
          Invalid(root + ".tools", "name '" + name + "' is not a builtin or mcp.<server>[.<tool>] name");
      } else if (std::find(known.begin(), known.end(), name) == known.end()) {
        std::string listed;
        for (const std::string& tool : known) listed += (listed.empty() ? "" : ", ") + tool;
        Invalid(root + ".tools", "name '" + name + "' is not a builtin tool (" + listed + ")");
      }
      entry.tools.push_back(name);
    }
  }
  return entry;
}

TranscriptionPatch ReadTranscriptionPatch(const std::string& config_path,
                                          const std::string& agent_name) {
  std::ifstream file(config_path);
  if (!file.is_open()) {
    throw std::system_error{config::errc::invalid_config, "cannot open " + config_path};
  }
  const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  const std::optional<json::value> parsed = json::TryParse(text);
  if (!parsed || !parsed->is_object()) {
    throw std::system_error{config::errc::invalid_config, config_path + " is not a JSON object"};
  }
  const std::string own = json::ValueOrDefault<std::string>(*parsed, "name", "");
  if (own != agent_name) {
    throw std::system_error{config::errc::invalid_config,
                            config_path + " does not describe agent '" + agent_name + "'"};
  }
  TranscriptionPatch patch;
  if (const auto* transcription = parsed->as_object().if_contains("transcription");
      transcription != nullptr && transcription->is_object()) {
    patch.address = json::ValueOrDefault<std::string>(*transcription, "address", "");
    patch.path = json::ValueOrDefault<std::string>(*transcription, "path", "");
    patch.model = json::ValueOrDefault<std::string>(*transcription, "model", "");
  }
  return patch;
}

WebSearchPatch ReadWebSearchPatch(const std::string& config_path,
                                  const std::string& agent_name) {
  std::ifstream file(config_path);
  if (!file.is_open()) {
    throw std::system_error{config::errc::invalid_config, "cannot open " + config_path};
  }
  const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  const std::optional<json::value> parsed = json::TryParse(text);
  if (!parsed || !parsed->is_object()) {
    throw std::system_error{config::errc::invalid_config, config_path + " is not a JSON object"};
  }
  const std::string own = json::ValueOrDefault<std::string>(*parsed, "name", "");
  if (own != agent_name) {
    throw std::system_error{config::errc::invalid_config,
                            config_path + " does not describe agent '" + agent_name + "'"};
  }
  WebSearchPatch patch;
  if (const auto* web_search = parsed->as_object().if_contains("web_search");
      web_search != nullptr && web_search->is_object()) {
    patch.address = json::ValueOrDefault<std::string>(*web_search, "address", "");
    patch.path = json::ValueOrDefault<std::string>(*web_search, "path", "");
    patch.api_key = json::ValueOrDefault<std::string>(*web_search, "api_key", "");
  }
  return patch;
}

}  // namespace pu::config

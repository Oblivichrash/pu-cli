// SPDX-License-Identifier: GPL-3.0-only
#include "pu/config/error.hpp"
#include "core/error.hpp"
#include <system_error>
#include "pu/config/agents.hpp"
#include "config/agent_reader.hpp"


#include "pu/core/json.hpp"
#include "core/logging.hpp"
#include "core/platform.hpp"
#include "core/text.hpp"
#include "pu/products/product.hpp"

#include "config/os_reason.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <ranges>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace pu::config {

namespace {

std::string AgentNameFor(const products::ModelEntry& model, const std::string& product) {
  const std::optional<products::ProductId> id = products::ParseProductId(product);
  if (id && products::ProductPrefixesAgentName(*id)) return product + "-" + model.id;
  return model.id;
}

std::string StringMember(const boost::json::object& object, const char* key) {
  const auto it = object.find(key);
  if (it == object.end() || !it->value().is_string()) return {};
  return boost::json::value_to<std::string>(it->value());
}

}  // unnamed namespace

std::string FormatAgentEntry(const products::ModelEntry& model, const boost::json::value& source) {
  const boost::json::object* src = source.if_object();
  if (src == nullptr) throw std::system_error{config::errc::invalid_config, "Cannot render an entry from something that is not an object"};

  const boost::json::object* endpoint = nullptr;
  if (const auto it = src->find("model_binding"); it != src->end()) endpoint = it->value().if_object();
  if (endpoint == nullptr)
    throw std::system_error{config::errc::invalid_config, "The agent this command runs as carries no endpoint to copy"};

  const std::string product = StringMember(*endpoint, "product");

  boost::json::object entry;
  entry["name"] = AgentNameFor(model, product);

  std::string description = model.id + " via " + product;
  if (!model.caps.credits.empty()) description += ", " + model.caps.credits;
  entry["description"] = std::move(description);

  boost::json::object copied = *endpoint;
  copied.erase("api_key");
  copied["model"] = model.id;
  if (model.caps.reasoning && model.caps.reasoning->requires_level &&
      !model.caps.reasoning->levels.empty()) {
    const std::string named = StringMember(copied, "reasoning_effort");
    if (named.empty()) {
      copied["reasoning_effort"] =
          std::string(products::ReasoningEffortName(model.caps.reasoning->levels.back()));
    }
  }
  entry["model_binding"] = std::move(copied);

  for (const char* key : {"security", "mcp_servers"}) {
    if (const auto it = src->find(key); it != src->end()) entry[key] = it->value();
  }

  return json::PrettyPrint(boost::json::value(std::move(entry)));
}

std::optional<boost::json::value> FindRawAgentEntry(const std::string& config_path,
                                                    const std::string& agent_name) {
  std::ifstream file(config_path);
  if (!file.is_open()) return std::nullopt;

  std::ostringstream buffer;
  buffer << file.rdbuf();

  json::value parsed;
  try {
    parsed = json::parse(buffer.str());
  } catch (const boost::system::system_error&) {
    return std::nullopt;
  }

  const boost::json::object* fields = parsed.if_object();
  if (fields == nullptr) return std::nullopt;
  const std::string own = StringMember(*fields, "name");
  if (own != agent_name) return std::nullopt;
  return parsed;
}

std::string FindConfigPath() {
  const char* explicit_config = std::getenv("PU_AGENTS_CONFIG");
  if (explicit_config && *explicit_config) {
    const std::filesystem::path named = explicit_config;
    if (std::filesystem::exists(named)) return named.string();
  }

  const std::filesystem::path project = pu::WorkspaceRoot() / ".pu" / "agents.json";
  if (std::filesystem::exists(project)) return project.string();

  const char* home = std::getenv("HOME");
  if (home) {
    const std::filesystem::path user = std::filesystem::path(home) / ".pu" / "agents.json";
    if (std::filesystem::exists(user)) return user.string();
  }

  return {};
}

class ConfigLock {
 public:
  explicit ConfigLock(const std::string& path) {
#ifdef _WIN32
    const std::string lock_path = path + ".lock";
    handle_ = CreateFileA(lock_path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                          FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle_ != INVALID_HANDLE_VALUE) held_ = LockHeld(*this);
#else
    const std::string lock_path = path + ".lock";
    fd_ = ::open(lock_path.c_str(), O_CREAT | O_RDWR, 0600);
    held_ = fd_ >= 0 && ::flock(fd_, LOCK_EX) == 0;
#endif
  }

  ~ConfigLock() { Release(); }

  ConfigLock(const ConfigLock&) = delete;
  ConfigLock& operator=(const ConfigLock&) = delete;

  void Release() {
    if (!held_) return;
    held_ = false;
#ifdef _WIN32
    if (handle_ != INVALID_HANDLE_VALUE) {
      UnlockFileEx(handle_, 0, MAXDWORD, MAXDWORD, &overlapped_);
      CloseHandle(handle_);
      handle_ = INVALID_HANDLE_VALUE;
    }
#else
    if (fd_ >= 0) {
      ::flock(fd_, LOCK_UN);
      ::close(fd_);
      fd_ = -1;
    }
#endif
  }

 private:
#ifdef _WIN32
  static bool LockHeld(ConfigLock& self) {
    if (self.handle_ == INVALID_HANDLE_VALUE) return false;
    std::memset(&self.overlapped_, 0, sizeof(self.overlapped_));
    return ::LockFileEx(self.handle_, LOCKFILE_EXCLUSIVE_LOCK, 0, MAXDWORD, MAXDWORD,
                        &self.overlapped_) != 0;
  }
  HANDLE handle_ = INVALID_HANDLE_VALUE;
  OVERLAPPED overlapped_{};
#else
  int fd_ = -1;
#endif
  bool held_ = false;
};

void ReplaceFileText(const std::string& path, const std::string& text) {
  const std::string staged = path + "." + std::to_string(platform::CurrentProcessId()) + ".tmp";
  {
    std::ofstream out(staged, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
      throw std::system_error{config::errc::invalid_config, "cannot write " + staged + OsReason()};
    out << text;
    out.flush();
    if (!out) throw std::system_error{config::errc::invalid_config, "cannot write " + staged + OsReason()};
  }
#ifdef _WIN32
  if (!::MoveFileExW(std::filesystem::path(staged).wstring().c_str(),
                     std::filesystem::path(path).wstring().c_str(), MOVEFILE_REPLACE_EXISTING)) {
    std::error_code ignored;
    if (!::DeleteFileW(std::filesystem::path(path).wstring().c_str()) ||
        !::MoveFileW(std::filesystem::path(staged).wstring().c_str(),
                     std::filesystem::path(path).wstring().c_str())) {
      const std::error_code reason(::GetLastError(), std::system_category());
      std::filesystem::remove(staged, ignored);
      throw std::system_error{config::errc::invalid_config,
                              "cannot replace " + path + ": " + reason.message()};
    }
  }
#else
  std::error_code ec;
  std::filesystem::rename(staged, path, ec);
  if (ec) {
    std::filesystem::remove(staged, ec);
    throw std::system_error{config::errc::invalid_config, "cannot replace " + path + ": " + ec.message()};
  }
#endif
}

void UpdateAgentModelBinding(const std::string& config_path, const ModelBindingUpdate& update) {
  ConfigLock lock(config_path);
  std::string original;
  {
    std::ifstream file(config_path);
    if (!file.is_open())
      throw std::system_error{config::errc::invalid_config, "cannot open " + config_path + OsReason()};
    original.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
  }
  std::optional<json::value> parsed = json::TryParse(original);
  if (!parsed) throw std::system_error{config::errc::invalid_config, config_path + " is not JSON"};
  json::value& root = *parsed;
  if (!root.is_object()) throw std::system_error{config::errc::invalid_config, config_path + " is not a JSON object"};
  if (!json::HasKey(root, "model_binding") || !root.at("model_binding").is_object())
    throw std::system_error{config::errc::invalid_config, config_path + " has no endpoint to change"};
  boost::json::object& endpoint = root.at("model_binding").as_object();
  endpoint["product"] = update.product;
  endpoint["model"] = update.model;
  endpoint["protocol"] = update.protocol;
  if (update.address.empty()) {
    endpoint.erase("address");
  } else {
    endpoint["address"] = update.address;
  }
  if (update.temperature) endpoint["temperature"] = *update.temperature;
  if (update.reasoning_effort) {
    endpoint["reasoning_effort"] =
        std::string(products::ReasoningEffortName(*update.reasoning_effort));
  } else {
    endpoint.erase("reasoning_effort");
  }
  if (update.reasoning_budget) {
    endpoint["reasoning_budget"] = *update.reasoning_budget;
  } else {
    endpoint.erase("reasoning_budget");
  }
  if (update.max_tokens) {
    endpoint["max_tokens"] = *update.max_tokens;
  } else {
    endpoint.erase("max_tokens");
  }
  if (update.top_p) {
    endpoint["top_p"] = *update.top_p;
  } else {
    endpoint.erase("top_p");
  }
  if (update.frequency_penalty) {
    endpoint["frequency_penalty"] = *update.frequency_penalty;
  } else {
    endpoint.erase("frequency_penalty");
  }
  if (update.presence_penalty) {
    endpoint["presence_penalty"] = *update.presence_penalty;
  } else {
    endpoint.erase("presence_penalty");
  }
  if (update.seed) {
    endpoint["seed"] = *update.seed;
  } else {
    endpoint.erase("seed");
  }
  if (update.context_window) {
    endpoint["context_window"] = *update.context_window;
  }
  // context_window is required: never erase it on an update
  const std::string text = boost::json::serialize(root);
  std::optional<json::value> written = json::TryParse(text);
  if (!written) throw std::system_error{config::errc::invalid_config, config_path + " would not read back as JSON"};
  ReadAgentEntry(*written);

  ReplaceFileText(config_path, text);
}

void UpdateAgentTranscription(const std::string& config_path, const TranscriptionPatch& patch) {
  ConfigLock lock(config_path);
  std::ifstream file(config_path);
  if (!file.is_open())
    throw std::system_error{config::errc::invalid_config, "cannot open " + config_path + OsReason()};
  const std::string original((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  std::optional<json::value> parsed = json::TryParse(original);
  if (!parsed) throw std::system_error{config::errc::invalid_config, config_path + " is not JSON"};
  json::value& root = *parsed;
  if (!root.is_object()) throw std::system_error{config::errc::invalid_config, config_path + " is not a JSON object"};

  boost::json::value* raw_transcription = root.as_object().if_contains("transcription");
  if (raw_transcription != nullptr && !raw_transcription->is_object()) {
    throw std::system_error{config::errc::invalid_config,
                            config_path + " has a transcription field that is not an object"};
  }
  boost::json::object* transcription =
      raw_transcription != nullptr ? &raw_transcription->as_object() : nullptr;

  auto assign = [&root, &transcription](const char* key, const std::string& value) {
    if (value.empty()) {
      if (transcription != nullptr) transcription->erase(key);
      return;
    }
    if (transcription == nullptr) {
      root.as_object()["transcription"] = boost::json::object{};
      transcription = &root.at("transcription").as_object();
    }
    (*transcription)[key] = value;
  };
  assign("address", patch.address);
  assign("path", patch.path);
  assign("model", patch.model);

  if (transcription != nullptr && transcription->empty()) {
    root.as_object().erase("transcription");
  }

  const std::string text = boost::json::serialize(root);
  std::optional<json::value> written = json::TryParse(text);
  if (!written) throw std::system_error{config::errc::invalid_config, config_path + " would not read back as JSON"};
  ReadAgentEntry(*written);

  ReplaceFileText(config_path, text);
}

void UpdateAgentWebSearch(const std::string& config_path,
                          const WebSearchPatch& patch) {
  ConfigLock lock(config_path);
  std::ifstream file(config_path);
  if (!file.is_open())
    throw std::system_error{config::errc::invalid_config, "cannot open " + config_path + OsReason()};
  const std::string original((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  std::optional<json::value> parsed = json::TryParse(original);
  if (!parsed) throw std::system_error{config::errc::invalid_config, config_path + " is not JSON"};
  json::value& root = *parsed;
  if (!root.is_object()) throw std::system_error{config::errc::invalid_config, config_path + " is not a JSON object"};

  boost::json::value* raw_web_search = root.as_object().if_contains("web_search");
  if (raw_web_search != nullptr && !raw_web_search->is_object()) {
    throw std::system_error{config::errc::invalid_config,
                            config_path + " has a web_search field that is not an object"};
  }
  boost::json::object* web_search =
      raw_web_search != nullptr ? &raw_web_search->as_object() : nullptr;

  auto assign = [&root, &web_search](const char* key, const std::string& value) {
    if (value.empty()) {
      if (web_search != nullptr) web_search->erase(key);
      return;
    }
    if (web_search == nullptr) {
      root.as_object()["web_search"] = boost::json::object{};
      web_search = &root.at("web_search").as_object();
    }
    (*web_search)[key] = value;
  };
  assign("address", patch.address);
  assign("path", patch.path);
  assign("api_key", patch.api_key);

  if (web_search != nullptr && web_search->empty()) {
    root.as_object().erase("web_search");
  }

  const std::string text = boost::json::serialize(root);
  std::optional<json::value> written = json::TryParse(text);
  if (!written) throw std::system_error{config::errc::invalid_config, config_path + " would not read back as JSON"};
  ReadAgentEntry(*written);

  ReplaceFileText(config_path, text);
}

std::optional<ServeOptions> FindServeOptions() {
  const std::string path = FindConfigPath();
  if (path.empty()) return std::nullopt;

  std::ifstream file(path);
  if (!file.is_open()) return std::nullopt;

  json::value j;
  try {
    std::ostringstream buffer;
    buffer << file.rdbuf();
    j = json::parse(buffer.str());
  } catch (const boost::system::system_error&) {
    return std::nullopt;
  }

  if (!json::HasKey(j, "serve") || !j.at("serve").is_object()) return std::nullopt;
  const json::value& serve = j.at("serve");

  ServeOptions options;
  if (json::HasKey(serve, "bind") && serve.at("bind").is_string()) {
    options.bind = ExpandEnvironment(boost::json::value_to<std::string>(serve.at("bind")));
    if (options.bind->empty()) options.bind = std::nullopt;
  }
  if (json::HasKey(serve, "port")) {
    if (serve.at("port").is_int64()) {
      const auto port = serve.at("port").as_int64();
      if (port >= 1 && port <= 65535) {
        options.port = static_cast<std::uint16_t>(port);
      } else {
        spdlog::warn("Ignoring serve.port {}: not a port number", port);
      }
    } else {
      spdlog::warn("Ignoring serve.port: not a whole number");
    }
  }

  if (!options.bind && !options.port) return std::nullopt;
  return options;
}

std::optional<std::uint16_t> ParsePort(const std::string& text) {
  if (text.empty() || text.size() > 5) return std::nullopt;
  std::uint32_t value = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') return std::nullopt;
    value = value * 10 + static_cast<std::uint32_t>(c - '0');
  }
  if (value < 1 || value > 65535) return std::nullopt;
  return static_cast<std::uint16_t>(value);
}

ListenOptions ResolveListenOptions(const std::optional<std::string>& flag_bind,
                                   const std::optional<std::string>& flag_port,
                                   const std::optional<std::string>& env_bind,
                                   const std::optional<std::string>& env_port,
                                   const std::optional<ServeOptions>& from_file) {
  ListenOptions options;
  if (flag_bind || env_bind) {
    options.bind = flag_bind ? *flag_bind : *env_bind;
  } else if (from_file && from_file->bind) {
    options.bind = *from_file->bind;
  }

  const std::optional<std::string>* named = nullptr;
  const char* source = "";
  if (flag_port) {
    named = &flag_port;
    source = "--port";
  } else if (env_port) {
    named = &env_port;
    source = "PU_SERVE_PORT";
  }

  if (named == nullptr) {
    if (from_file && from_file->port) options.port = *from_file->port;
  } else if (const auto port = ParsePort(**named)) {
    options.port = *port;
  } else {
    std::cerr << "Warning: invalid " << source << " '" << **named << "', using " << options.port
              << "\n";
  }
  return options;
}

std::string ResolveAgainst(const std::filesystem::path& dir, const std::string& value) {
  if (value.empty()) return value;
  const std::filesystem::path path(value);
  if (path.is_absolute()) return value;
  std::error_code ec;
  if (!std::filesystem::exists(dir / path, ec)) return value;
  return (dir / path).lexically_normal().string();
}

json::value ReadJsonFile(const std::filesystem::path& path) {
  std::ifstream file(path);
  if (!file.is_open())
    throw std::system_error{config::errc::invalid_config,
                            "Configuration file not found: " + path.string() + OsReason()};
  std::ostringstream buffer;
  buffer << file.rdbuf();
  std::optional<json::value> parsed = json::TryParse(buffer.str());
  if (!parsed) throw std::system_error{config::errc::invalid_config, "Failed to parse configuration JSON: " + path.string()};
  return std::move(*parsed);
}

const std::vector<std::string>& BuiltinToolNames() {
  static const std::vector<std::string> names{"bash", "edit", "read_file", "ask_dir",
                                              "speak", "transcribe", "web_search"};
  return names;
}

bool EnablesTool(const AgentEntry& agent, const std::string& name) {
  if (agent.tools.empty()) return true;
  for (const std::string& entry : agent.tools) {
    if (entry == name) return true;
    if (name.size() > entry.size() && name.compare(0, entry.size(), entry) == 0 &&
        name[entry.size()] == '.') {
      return true;
    }
  }
  return false;
}

std::string ComposeSystemPrompt(const AgentEntry& agent) {
  std::string prompt = agent.model_binding.system_prompt.value_or("");
  std::string identity;
  if (!agent.name.empty()) identity += "Agent: " + agent.name + "\n";
  if (!agent.description.empty()) identity += "Role: " + agent.description + "\n";
  if (identity.empty()) return prompt;
  if (!prompt.empty()) prompt += "\n\n";
  return prompt + "=== Identity ===\n" + identity;
}

AgentEntry LoadAgentConfig(const std::string& config_path) {
  const json::value j = ReadJsonFile(config_path);
  AgentEntry entry = ReadAgentEntry(j);
  if (entry.name.empty()) {
    throw std::system_error{config::errc::invalid_config, config_path +
                           " describes one agent, so it must name itself: add a \"name\" field"};
  }
  const std::filesystem::path dir = std::filesystem::path(config_path).parent_path();
  entry.source_dir = dir;
  for (config::McpServerConfig& server : entry.mcp_servers) {
    server.command = ResolveAgainst(dir, server.command);
    for (std::string& arg : server.args) arg = ResolveAgainst(dir, arg);
  }
  return entry;
}

}  // namespace pu::config

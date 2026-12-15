// SPDX-License-Identifier: GPL-3.0-only
#include "pu/config/error.hpp"
#include "pu/core/error.hpp"
#include <system_error>
#include "pu/config/agents.hpp"


#include "pu/core/json.hpp"
#include "pu/core/logging.hpp"
#include "pu/core/platform.hpp"
#include "pu/core/text.hpp"
#include "pu/model/vendor.hpp"

#include "config/os_reason.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <ranges>
#include <regex>
#include <set>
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

const std::set<std::string> kAgentKeys{"name",          "description", "model_binding",
                                       "security",      "paging",      "mcp_servers",
                                       "delegates",     "tools",       "system_prompt",
                                       "persona",       "serve",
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

void RequireKnownKeys(const boost::json::object& object, const std::set<std::string>& known,
                      const std::string& where) {
  for (const auto& [key, value] : object) {
    (void)value;
    if (known.count(std::string(key)) == 0) {
      throw std::system_error{config::errc::invalid_config,
                              "'" + std::string(key) + "' in " + where +
                                  " is not read by this build"};
    }
  }
}

std::string ExpandEnvVars(const std::string& input) {
  static const std::regex env_re(R"(\$\{([^}]+)\})");
  std::string result = input;
  std::smatch match;
  while (std::regex_search(result, match, env_re)) {
    const char* env_val = std::getenv(match[1].str().c_str());
    std::string replacement = env_val ? env_val : "";
    if (!env_val) spdlog::warn("Environment variable not set: {}", match[1].str());
    result.replace(match.position(0), match.length(0), replacement);
  }
  return result;
}

std::vector<std::string> StringList(const json::value& j, boost::json::string_view key) {
  std::vector<std::string> entries;
  for (const auto& item : json::ValueOrDefault<boost::json::array>(j, key, {})) {
    if (item.is_string()) entries.push_back(boost::json::value_to<std::string>(item));
  }
  return entries;
}

SecurityPolicy ParseSecurityPolicy(const json::value& j) {
  RequireKnownKeys(j.as_object(), kSecurityKeys, "security");
  SecurityPolicy policy;
  policy.sandbox_root = json::ValueOrDefault<std::string>(j, "sandbox_root", policy.sandbox_root);
  policy.max_command_length =
      json::ValueOrDefault<std::size_t>(j, "max_command_length", policy.max_command_length);
  policy.forbidden_patterns = StringList(j, "forbidden_patterns");
  policy.approval_patterns = StringList(j, "approval_patterns");
  return policy;
}

paging::Budget ParsePaging(const json::value& j) {
  RequireKnownKeys(j.as_object(), kPagingKeys, "paging");
  paging::Budget budget;
  budget.page_lines = json::ValueOrDefault<std::size_t>(j, "page_lines", budget.page_lines);
  budget.max_lines = json::ValueOrDefault<std::size_t>(j, "max_lines", budget.max_lines);
  budget.page_bytes = json::ValueOrDefault<std::size_t>(j, "page_bytes", budget.page_bytes);
  budget.capture_bytes = json::ValueOrDefault<std::size_t>(j, "capture_bytes", budget.capture_bytes);
  budget.retain_bytes = json::ValueOrDefault<std::size_t>(j, "retain_bytes", budget.retain_bytes);
  budget.retain_buffers =
      json::ValueOrDefault<std::size_t>(j, "retain_buffers", budget.retain_buffers);
  budget.retain_payload_bytes = json::ValueOrDefault<std::size_t>(
      j, "retain_payload_bytes", budget.retain_payload_bytes);
  budget.max_payload_bytes =
      json::ValueOrDefault<std::size_t>(j, "max_payload_bytes", budget.max_payload_bytes);
  budget.max_image_bytes =
      json::ValueOrDefault<std::size_t>(j, "max_image_bytes", budget.max_image_bytes);
  budget.max_audio_bytes =
      json::ValueOrDefault<std::size_t>(j, "max_audio_bytes", budget.max_audio_bytes);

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

model::ModelBinding ParseModelBinding(const json::value& j) {
  model::ModelBinding cfg;
  model::ReadModelBindingFields(cfg, j);
  cfg.address = ExpandEnvVars(cfg.address);
  cfg.model = ExpandEnvVars(cfg.model);
  cfg.api_key = model::ApiKeyFromEnvironment(cfg.vendor);
  if (json::HasKey(j, "system_prompt"))
    cfg.system_prompt = ExpandEnvVars(boost::json::value_to<std::string>(j.at("system_prompt")));
  if (cfg.transcription_address) cfg.transcription_address = ExpandEnvVars(*cfg.transcription_address);
  cfg.transcription_path = ExpandEnvVars(cfg.transcription_path);
  if (cfg.transcription_api_key)
    cfg.transcription_api_key = ExpandEnvVars(*cfg.transcription_api_key);
  if (cfg.speech_address) cfg.speech_address = ExpandEnvVars(*cfg.speech_address);
  if (cfg.speech_voice) cfg.speech_voice = ExpandEnvVars(*cfg.speech_voice);
  return cfg;
}

std::vector<McpServerConfig> ParseMcpServers(const json::value& j) {
  std::vector<McpServerConfig> servers;
  if (!j.is_array()) return servers;
  for (std::size_t i = 0; i < j.as_array().size(); ++i) {
    const auto& item = j.as_array()[i];
    if (!item.is_object())
      throw std::system_error{config::errc::invalid_config,
                              "mcp_servers[" + std::to_string(i) + "] must be an object"};
    RequireKnownKeys(item.as_object(), kMcpServerKeys,
                     "mcp_servers[" + std::to_string(i) + "]");
    McpServerConfig srv;
    srv.name = json::ValueOrDefault<std::string>(item, "name", "");
    srv.command = json::ValueOrDefault<std::string>(item, "command", "");
    if (json::HasKey(item, "args") && item.at("args").is_array()) {
      for (const auto& a : item.at("args").as_array())
        if (a.is_string()) srv.args.push_back(boost::json::value_to<std::string>(a));
    }
    if (json::HasKey(item, "url") && item.at("url").is_string())
      srv.url = ExpandEnvVars(boost::json::value_to<std::string>(item.at("url")));
    if (json::HasKey(item, "headers") && item.at("headers").is_object()) {
      for (const auto& kv : item.at("headers").as_object()) {
        if (kv.value().is_string())
          srv.headers[std::string(kv.key())] =
              ExpandEnvVars(boost::json::value_to<std::string>(kv.value()));
      }
    }
    srv.timeout_ms = json::ValueOrDefault<int>(item, "timeout_ms", srv.timeout_ms);
    if (srv.timeout_ms <= 0) {
      spdlog::warn("MCP server '{}' asked for timeout_ms={}; using the default", srv.name,
                   srv.timeout_ms);
      srv.timeout_ms = config::McpServerConfig{}.timeout_ms;
    }

    if (!srv.name.empty() && (!srv.command.empty() || !srv.url.empty()))
      servers.push_back(std::move(srv));
    else
      spdlog::warn("Skipping MCP server entry with missing name, command, or url");
  }
  return servers;
}

AgentEntry ParseAgentEntry(const json::value& j) {
  if (!j.is_object())
    throw std::system_error{config::errc::invalid_config, "an agent file must be a JSON object"};
  RequireKnownKeys(j.as_object(), kAgentKeys, "agent");
  AgentEntry entry;
  entry.name = json::ValueOrDefault<std::string>(j, "name", "");
  entry.description = json::ValueOrDefault<std::string>(j, "description", "");
  if (!json::HasKey(j, "model_binding") || !j.at("model_binding").is_object())
    throw std::system_error{config::errc::invalid_config, "Missing model_binding: an agent file describes one agent's endpoint"};
  entry.model_binding = ParseModelBinding(j.at("model_binding"));
  if (entry.model_binding.address.empty())
    entry.model_binding.address = model::DefaultAddressFor(entry.model_binding.vendor, entry.model_binding.protocol);
  if (entry.model_binding.model.empty()) throw std::system_error{config::errc::invalid_config, "Missing model in model_binding"};
  if (json::HasKey(j, "system_prompt")) {
    if (!j.at("system_prompt").is_string())
      throw std::system_error{config::errc::invalid_config, "system_prompt must be a string"};
    if (entry.model_binding.system_prompt)
      throw std::system_error{config::errc::invalid_config,
                              "the agent names both system_prompt and model_binding.system_prompt; keep one"};
    entry.model_binding.system_prompt = ExpandEnvVars(boost::json::value_to<std::string>(j.at("system_prompt")));
  }

  if (json::HasKey(j, "security")) {
    if (!j.at("security").is_object())
      throw std::system_error{config::errc::invalid_config, "security must be an object"};
    entry.security = ParseSecurityPolicy(j.at("security"));
  }
  if (json::HasKey(j, "paging")) {
    if (!j.at("paging").is_object())
      throw std::system_error{config::errc::invalid_config, "paging must be an object"};
    entry.paging = ParsePaging(j.at("paging"));
  }
  if (json::HasKey(j, "mcp_servers")) {
    if (!j.at("mcp_servers").is_array())
      throw std::system_error{config::errc::invalid_config, "mcp_servers must be an array"};
    entry.mcp_servers = ParseMcpServers(j.at("mcp_servers"));
  }

  if (json::HasKey(j, "delegates")) {
    const json::value& list = j.at("delegates");
    if (!list.is_array()) throw std::system_error{config::errc::invalid_config, "delegates must be an array of agent names"};
    for (const auto& item : list.as_array()) {
      if (!item.is_string()) throw std::system_error{config::errc::invalid_config, "delegates must be an array of agent names"};
      entry.delegates.push_back(boost::json::value_to<std::string>(item));
    }
  }
  if (json::HasKey(j, "delegation")) {
    const std::string stance = boost::json::value_to<std::string>(j.at("delegation"));
    if (stance != "open" && stance != "closed") {
      throw std::system_error{config::errc::invalid_config,
                              "delegation must be \"open\" or \"closed\", not '" + stance + "'"};
    }
    entry.delegation = stance;
  }

  if (json::HasKey(j, "tools")) {
    const json::value& list = j.at("tools");
    if (!list.is_array()) throw std::system_error{config::errc::invalid_config, "tools must be an array of tool names"};
    const auto& known = BuiltinToolNames();
    for (const auto& item : list.as_array()) {
      if (!item.is_string()) throw std::system_error{config::errc::invalid_config, "tools must be an array of tool names"};
      const std::string name = boost::json::value_to<std::string>(item);
      // An mcp name is checked by shape only: the server connects after the file is read, and
      // a tool it never serves simply registers nothing. mcp.<server> takes a whole server,
      // mcp.<server>.<tool> takes one tool of it.
      if (name.rfind("mcp.", 0) == 0) {
        const std::string rest = name.substr(4);
        if (rest.empty() || rest.front() == '.' || rest.back() == '.') {
          throw std::system_error{
              config::errc::invalid_config,
              "tools name '" + name + "' is not a builtin tool or an mcp.<server>[.<tool>] name"};
        }
      } else if (std::find(known.begin(), known.end(), name) == known.end()) {
        std::string listed;
        for (const std::string& tool : known) listed += (listed.empty() ? "" : ", ") + tool;
        throw std::system_error{config::errc::invalid_config, "tools names '" + name + "', which is not a builtin tool (" +
                               listed + ")"};
      }
      entry.tools.push_back(name);
    }
  }

  return entry;
}

}  // unnamed namespace

namespace {

std::string AgentNameFor(const model::ModelEntry& model, const std::string& vendor) {
  const std::optional<model::VendorId> id = model::ParseVendorId(vendor);
  if (id && model::VendorPrefixesAgentName(*id)) return vendor + "-" + model.id;
  return model.id;
}

std::string StringMember(const boost::json::object& object, const char* key) {
  const auto it = object.find(key);
  if (it == object.end() || !it->value().is_string()) return {};
  return boost::json::value_to<std::string>(it->value());
}

}  // unnamed namespace

std::string FormatAgentEntry(const model::ModelEntry& model, const boost::json::value& source) {
  const boost::json::object* src = source.if_object();
  if (src == nullptr) throw std::system_error{config::errc::invalid_config, "Cannot render an entry from something that is not an object"};

  const boost::json::object* endpoint = nullptr;
  if (const auto it = src->find("model_binding"); it != src->end()) endpoint = it->value().if_object();
  if (endpoint == nullptr)
    throw std::system_error{config::errc::invalid_config, "The agent this command runs as carries no endpoint to copy"};

  const std::string vendor = StringMember(*endpoint, "vendor");

  boost::json::object entry;
  entry["name"] = AgentNameFor(model, vendor);

  std::string description = model.id + " via " + vendor;
  if (!model.caps.credits.empty()) description += ", " + model.caps.credits;
  entry["description"] = std::move(description);

  boost::json::object copied = *endpoint;
  copied.erase("api_key");
  copied["model"] = model.id;
  if (model.caps.only_reasoning && !model.caps.efforts.empty()) {
    const std::string named = StringMember(copied, "thinking");
    if (named.empty() || named == "auto") copied["thinking"] = model.caps.efforts.back();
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
      std::filesystem::remove(staged, ignored);
      throw std::system_error{config::errc::invalid_config, "cannot replace " + path};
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
  endpoint["vendor"] = update.vendor;
  endpoint["model"] = update.model;
  endpoint["protocol"] = update.protocol;
  if (update.address.empty()) {
    endpoint.erase("address");
  } else {
    endpoint["address"] = update.address;
  }
  endpoint["temperature"] = update.temperature;
  if (update.thinking.empty() || update.thinking == "auto") {
    endpoint.erase("thinking");
  } else {
    endpoint["thinking"] = update.thinking;
  }
  if (update.thinking_budget) {
    endpoint["thinking_budget"] = *update.thinking_budget;
  } else {
    endpoint.erase("thinking_budget");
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
  if (update.seed) {
    endpoint["seed"] = *update.seed;
  } else {
    endpoint.erase("seed");
  }
  if (update.context_window) {
    endpoint["context_window"] = *update.context_window;
  } else {
    endpoint.erase("context_window");
  }
  if (update.transcription_address.empty()) {
    endpoint.erase("transcription_address");
  } else {
    endpoint["transcription_address"] = update.transcription_address;
  }
  if (update.transcription_path.empty()) {
    endpoint.erase("transcription_path");
  } else {
    endpoint["transcription_path"] = update.transcription_path;
  }

  const std::string text = boost::json::serialize(root);
  std::optional<json::value> written = json::TryParse(text);
  if (!written) throw std::system_error{config::errc::invalid_config, config_path + " would not read back as JSON"};
  ParseAgentEntry(*written);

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
    options.bind = ExpandEnvVars(boost::json::value_to<std::string>(serve.at("bind")));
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

void ApplyPersona(AgentEntry& entry, const json::value& table,
                  const std::filesystem::path& table_dir) {
  const bool names_file = json::HasKey(table, "persona");
  const bool inline_prompt = json::HasKey(table, "model_binding") &&
                             json::HasKey(table.at("model_binding"), "system_prompt");
  if (!names_file) return;
  if (!table.at("persona").is_string() || table.at("persona").get_string().empty()) {
    throw std::system_error{config::errc::invalid_config, "persona must be a path, in the table of " + entry.name};
  }
  if (inline_prompt) {
    throw std::system_error{config::errc::invalid_config, "the table of " + entry.name +
                           " names both persona and model_binding.system_prompt; keep one"};
  }

  const std::filesystem::path declared(boost::json::value_to<std::string>(table.at("persona")));
  const std::filesystem::path path = declared.is_absolute() ? declared : table_dir / declared;

  std::ifstream file(path, std::ios::binary);
  if (!file.is_open()) {
    throw std::system_error{config::errc::invalid_config, "persona file not found for " +
                                entry.name + ": " + path.string() + OsReason()};
  }
  std::ostringstream text;
  text << file.rdbuf();
  std::string prompt = text.str();
  while (!prompt.empty() && (prompt.back() == '\n' || prompt.back() == '\r')) prompt.pop_back();
  if (prompt.empty()) {
    throw std::system_error{config::errc::invalid_config, "persona file for " + entry.name + " is empty: " + path.string()};
  }
  entry.model_binding.system_prompt = ExpandEnvVars(prompt);
}

const std::vector<std::string>& BuiltinToolNames() {
  static const std::vector<std::string> names{"bash", "write_file", "read_file", "ask_dir"};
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
  AgentEntry entry = ParseAgentEntry(j);
  if (entry.name.empty()) {
    throw std::system_error{config::errc::invalid_config, config_path +
                           " describes one agent, so it must name itself: add a \"name\" field"};
  }
  const std::filesystem::path dir = std::filesystem::path(config_path).parent_path();
  entry.source_dir = dir;
  ApplyPersona(entry, j, dir);
  for (config::McpServerConfig& server : entry.mcp_servers) {
    server.command = ResolveAgainst(dir, server.command);
    for (std::string& arg : server.args) arg = ResolveAgainst(dir, arg);
  }
  return entry;
}

}  // namespace pu::config

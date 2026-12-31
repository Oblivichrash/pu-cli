// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "pu/products/model_binding.hpp"
#include "pu/products/speech.hpp"
#include "pu/core/security_policy.hpp"
#include "pu/core/tool_types.hpp"

namespace pu::config {

struct McpServerConfig {
  std::string name;
  std::string command;
  std::vector<std::string> args;
  std::string url;
  std::map<std::string, std::string> headers;
  int timeout_ms = 5000;
};

// The speech vocabulary lives in `products/speech.hpp`: `llm::Transcribe`
// takes one and cannot name a config type without reaching up a layer.
using products::TranscriptionConfig;
using products::TranscriptionPatch;

struct WebSearchConfig {
  std::string address;
  std::string path;
  std::string api_key;
};

struct WebSearchPatch {
  std::string address;
  std::string path;
  std::string api_key;
};

struct AgentEntry {
  std::string name;
  std::string description;
  products::ModelBinding model_binding;
  TranscriptionConfig transcription;
  WebSearchConfig web_search;
  SecurityPolicy security;
  PagerBudget paging;
  PayloadBudget payloads;
  std::vector<McpServerConfig> mcp_servers;
  std::vector<std::string> delegates;
  std::string delegation = "closed";
  std::vector<std::string> tools;
  std::filesystem::path source_dir;
};

struct ServeOptions {
  std::optional<std::string> bind;
  std::optional<std::uint16_t> port;
};

std::optional<std::uint16_t> ParsePort(const std::string& text);

struct ListenOptions {
  std::string bind = "127.0.0.1";
  std::uint16_t port = 8080;
};

ListenOptions ResolveListenOptions(const std::optional<std::string>& flag_bind,
                                   const std::optional<std::string>& flag_port,
                                   const std::optional<std::string>& env_bind,
                                   const std::optional<std::string>& env_port,
                                   const std::optional<ServeOptions>& from_file);

std::string FormatAgentEntry(const products::ModelEntry& model, const boost::json::value& source);

std::optional<boost::json::value> FindRawAgentEntry(const std::string& config_path,
                                                    const std::string& agent_name);

std::string FindConfigPath();

struct ModelBindingUpdate {
  std::string product;
  std::string protocol;
  std::string model;
  std::string address;
  std::optional<float> temperature;
  std::optional<int> max_tokens;
  std::optional<float> top_p;
  std::optional<float> frequency_penalty;
  std::optional<float> presence_penalty;
  std::optional<int> seed;
  std::optional<int> context_window;
  std::optional<products::ReasoningEffort> reasoning_effort;
  std::optional<int> reasoning_budget;
};

void UpdateAgentModelBinding(const std::string& config_path, const ModelBindingUpdate& update);

void UpdateAgentTranscription(const std::string& config_path, const TranscriptionPatch& patch);
void UpdateAgentWebSearch(const std::string& config_path, const WebSearchPatch& patch);

const std::vector<std::string>& BuiltinToolNames();

// The tools list is the whole truth about what the model is given: builtin names exactly,
// mcp.<server> for a whole server's tools, mcp.<server>.<tool> for one tool of it. An empty
// list is every tool.
bool EnablesTool(const AgentEntry& agent, const std::string& name);

// The configured prompt with the agent's identity folded in, sent as the system prompt.
std::string ComposeSystemPrompt(const AgentEntry& agent);

std::optional<ServeOptions> FindServeOptions();

AgentEntry LoadAgentConfig(const std::string& config_path);

}  // namespace pu::config

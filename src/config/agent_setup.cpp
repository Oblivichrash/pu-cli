// SPDX-License-Identifier: GPL-3.0-only

#include "config/os_reason.hpp"
#include "pu/config/error.hpp"
#include "core/error.hpp"
#include <system_error>
#include "config/agent_setup.hpp"
#include "pu/core/json.hpp"


#include "pu/products/product.hpp"


#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

namespace pu::config {

namespace {

namespace json = pu::json;

// Written into agents.json by the setup wizard; there is no runtime fallback.
constexpr int kDefaultContextWindow = 1048576;

std::string Trimmed(const std::string& text) {
  const std::size_t first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return {};
  const std::size_t last = text.find_last_not_of(" \t\r\n");
  return text.substr(first, last - first + 1);
}

template <typename T>
void SetIfPresent(json::object& obj, const char* key, const std::optional<T>& value) {
  if (value) obj[key] = *value;
}

void SetIfPresentStr(json::object& obj, const char* key, const std::optional<std::string>& value) {
  if (value && !Trimmed(*value).empty()) obj[key] = Trimmed(*value);
}

}  // namespace

void ValidateSetupChoice(const SetupChoice& choice) {
  const std::string agent = Trimmed(choice.agent_name);
  if (agent.empty()) {
    throw std::system_error{config::errc::invalid_config, "an agent needs a name: it is what the session records as the one in use"};
  }

  const std::string model = Trimmed(choice.model);
  if (model.empty()) {
    throw std::system_error{config::errc::invalid_config, "a model binding needs a model: run the listing and pick one, or type its id"};
  }

  if (choice.context_window && *choice.context_window <= 0) {
    throw std::system_error{config::errc::invalid_config, "context_window must be positive"};
  }

  if (choice.max_tokens && *choice.max_tokens <= 0) {
    throw std::system_error{config::errc::invalid_config, "max_tokens must be positive"};
  }

  if (choice.temperature && (*choice.temperature < 0.0f || *choice.temperature > 2.0f)) {
    throw std::system_error{config::errc::invalid_config, "temperature must be between 0 and 2"};
  }

  if (choice.top_p && (*choice.top_p <= 0.0f || *choice.top_p > 1.0f)) {
    throw std::system_error{config::errc::invalid_config, "top_p must be between 0 and 1"};
  }

  if (choice.frequency_penalty && (*choice.frequency_penalty < -2.0f || *choice.frequency_penalty > 2.0f)) {
    throw std::system_error{config::errc::invalid_config, "frequency_penalty must be between -2 and 2"};
  }

  if (choice.presence_penalty && (*choice.presence_penalty < -2.0f || *choice.presence_penalty > 2.0f)) {
    throw std::system_error{config::errc::invalid_config, "presence_penalty must be between -2 and 2"};
  }

  if (choice.reasoning_budget && *choice.reasoning_budget <= 0) {
    throw std::system_error{config::errc::invalid_config, "reasoning_budget must be positive"};
  }

  const std::string_view env_name = products::ApiKeyEnvFor(choice.product);
  if (products::RouteKeyRequired(choice.product, choice.protocol) &&
      !products::ApiKeyFromEnvironment(choice.product)) {
    throw std::system_error{config::errc::invalid_config,
                           std::string(products::ProductName(choice.product)) + " " +
                               std::string(products::ProtocolName(choice.protocol)) +
                               " reads its key from " + std::string(env_name) +
                               "; set that variable and run setup again"};
  }

  if (choice.delegation != "open" && choice.delegation != "closed") {
    throw std::system_error{config::errc::invalid_config, "delegation must be 'open' or 'closed'"};
  }
}

std::string RenderSetupConfig(const SetupChoice& choice) {
  json::object endpoint;
  endpoint["product"] = std::string(products::ProductName(choice.product));
  endpoint["protocol"] = std::string(products::ProtocolName(choice.protocol));
  SetIfPresentStr(endpoint, "address", std::make_optional<std::string>(Trimmed(choice.address)));
  endpoint["model"] = Trimmed(choice.model);
  SetIfPresent(endpoint, "temperature", choice.temperature);
  SetIfPresent(endpoint, "max_tokens", choice.max_tokens);
  SetIfPresent(endpoint, "top_p", choice.top_p);
  SetIfPresent(endpoint, "frequency_penalty", choice.frequency_penalty);
  SetIfPresent(endpoint, "presence_penalty", choice.presence_penalty);
  SetIfPresent(endpoint, "seed", choice.seed);
  if (!choice.stop.empty()) {
    boost::json::array stop_arr;
    for (const auto& s : choice.stop) stop_arr.push_back(boost::json::value(s));
    endpoint["stop"] = std::move(stop_arr);
  }
  if (choice.response_schema) endpoint["response_schema"] = *choice.response_schema;
  endpoint["context_window"] = choice.context_window.value_or(kDefaultContextWindow);
  SetIfPresentStr(endpoint, "reasoning_effort", choice.reasoning_effort);
  SetIfPresent(endpoint, "reasoning_budget", choice.reasoning_budget);
  SetIfPresentStr(endpoint, "speech_address", choice.speech_address);
  SetIfPresentStr(endpoint, "speech_voice", choice.speech_voice);

  json::object root;
  root["name"] = Trimmed(choice.agent_name);
  if (!Trimmed(choice.description).empty()) root["description"] = Trimmed(choice.description);
  if (!Trimmed(choice.system_prompt).empty()) root["system_prompt"] = Trimmed(choice.system_prompt);
  root["model_binding"] = std::move(endpoint);

  if (choice.transcription_address || choice.transcription_path || choice.transcription_model ||
      choice.transcription_api_key) {
    json::object transcription;
    SetIfPresentStr(transcription, "address", choice.transcription_address);
    SetIfPresentStr(transcription, "path", choice.transcription_path);
    SetIfPresentStr(transcription, "model", choice.transcription_model);
    SetIfPresentStr(transcription, "api_key", choice.transcription_api_key);
    root["transcription"] = std::move(transcription);
  }

  if (choice.web_search_address || choice.web_search_path || choice.web_search_api_key) {
    json::object web_search;
    SetIfPresentStr(web_search, "address", choice.web_search_address);
    SetIfPresentStr(web_search, "path", choice.web_search_path);
    SetIfPresentStr(web_search, "api_key", choice.web_search_api_key);
    root["web_search"] = std::move(web_search);
  }

  if (choice.sandbox_root || choice.max_command_length || !choice.forbidden_patterns.empty() ||
      !choice.approval_patterns.empty()) {
    json::object security;
    SetIfPresentStr(security, "sandbox_root", choice.sandbox_root);
    SetIfPresent(security, "max_command_length", choice.max_command_length);
    if (!choice.forbidden_patterns.empty()) {
      boost::json::array arr;
      for (const auto& p : choice.forbidden_patterns) arr.push_back(boost::json::value(p));
      security["forbidden_patterns"] = std::move(arr);
    }
    if (!choice.approval_patterns.empty()) {
      boost::json::array arr;
      for (const auto& p : choice.approval_patterns) arr.push_back(boost::json::value(p));
      security["approval_patterns"] = std::move(arr);
    }
    root["security"] = std::move(security);
  }

  if (choice.page_lines || choice.max_lines || choice.page_bytes || choice.capture_bytes ||
      choice.retain_bytes || choice.retain_buffers) {
    json::object paging;
    SetIfPresent(paging, "page_lines", choice.page_lines);
    SetIfPresent(paging, "max_lines", choice.max_lines);
    SetIfPresent(paging, "page_bytes", choice.page_bytes);
    SetIfPresent(paging, "capture_bytes", choice.capture_bytes);
    SetIfPresent(paging, "retain_bytes", choice.retain_bytes);
    SetIfPresent(paging, "retain_buffers", choice.retain_buffers);
    root["paging"] = std::move(paging);
  }

  if (choice.retain_payload_bytes || choice.max_image_bytes ||
      choice.max_audio_bytes || choice.max_payload_bytes) {
    json::object payloads;
    SetIfPresent(payloads, "retain_payload_bytes", choice.retain_payload_bytes);
    SetIfPresent(payloads, "max_image_bytes", choice.max_image_bytes);
    SetIfPresent(payloads, "max_audio_bytes", choice.max_audio_bytes);
    SetIfPresent(payloads, "max_payload_bytes", choice.max_payload_bytes);
    root["payloads"] = std::move(payloads);
  }

  if (!choice.delegates.empty()) {
    boost::json::array arr;
    for (const auto& d : choice.delegates) arr.push_back(boost::json::value(d));
    root["delegates"] = std::move(arr);
  }
  root["delegation"] = choice.delegation;

  if (!choice.tools.empty()) {
    boost::json::array arr;
    for (const auto& t : choice.tools) arr.push_back(boost::json::value(t));
    root["tools"] = std::move(arr);
  }

  if (choice.serve_bind || choice.serve_port) {
    json::object serve;
    SetIfPresentStr(serve, "bind", choice.serve_bind);
    SetIfPresent(serve, "port", choice.serve_port);
    root["serve"] = std::move(serve);
  }

  std::string text = boost::json::serialize(root);
  text += '\n';
  return text;
}

std::string WriteSetupConfig(const SetupChoice& choice, const std::string& workspace) {
  ValidateSetupChoice(choice);

  const std::filesystem::path dir = std::filesystem::path(workspace) / ".pu";
  const std::filesystem::path path = dir / "agents.json";

  std::error_code ec;
  if (std::filesystem::exists(path, ec)) {
    throw std::system_error{config::errc::invalid_config, "a configuration is already there: " + path.string()};
  }
  std::filesystem::create_directories(dir, ec);
  if (ec) {
    throw std::system_error{config::errc::invalid_config, "could not create " + dir.string() + ": " + ec.message()};
  }

  const std::string text = RenderSetupConfig(choice);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out.is_open()) {
    throw std::system_error{config::errc::invalid_config,
                            "could not write " + path.string() + OsReason()};
  }
  out << text;
  out.close();
  if (!out) {
    throw std::system_error{config::errc::invalid_config,
                            "could not write " + path.string() + OsReason()};
  }
  return path.string();
}

}  // namespace pu::config

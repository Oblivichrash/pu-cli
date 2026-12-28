// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "pu/products/model_binding.hpp"

namespace pu::config {

struct SetupChoice {
  std::string agent_name = "default";
  std::string description;
  std::string system_prompt;

  products::ProductId product;
  products::Protocol protocol;
  std::string address;
  std::string model;
  std::optional<float> temperature;
  std::optional<int> max_tokens;
  std::optional<float> top_p;
  std::optional<float> frequency_penalty;
  std::optional<float> presence_penalty;
  std::optional<int> seed;
  std::vector<std::string> stop;
  std::optional<boost::json::value> response_schema;
  std::optional<int> context_window;
  std::optional<std::string> reasoning_effort;
  std::optional<int> reasoning_budget;
  std::optional<std::string> speech_address;
  std::optional<std::string> speech_voice;

  std::optional<std::string> transcription_address;
  std::optional<std::string> transcription_path;
  std::optional<std::string> transcription_model;
  std::optional<std::string> transcription_api_key;

  std::optional<std::string> web_search_address;
  std::optional<std::string> web_search_path;
  std::optional<std::string> web_search_api_key;

  std::optional<std::string> sandbox_root;
  std::optional<std::size_t> max_command_length;
  std::vector<std::string> forbidden_patterns;
  std::vector<std::string> approval_patterns;

  std::optional<std::size_t> page_lines;
  std::optional<std::size_t> max_lines;
  std::optional<std::size_t> page_bytes;
  std::optional<std::size_t> capture_bytes;
  std::optional<std::size_t> retain_bytes;
  std::optional<std::size_t> retain_buffers;
  std::optional<std::size_t> retain_payload_bytes;
  std::optional<std::size_t> max_image_bytes;
  std::optional<std::size_t> max_audio_bytes;
  std::optional<std::size_t> max_payload_bytes;

  std::optional<std::string> serve_bind;
  std::optional<std::uint16_t> serve_port;

  std::vector<std::string> delegates;
  std::string delegation = "closed";
  std::vector<std::string> tools;
};

void ValidateSetupChoice(const SetupChoice& choice);

std::string RenderSetupConfig(const SetupChoice& choice);

std::string WriteSetupConfig(const SetupChoice& choice, const std::string& workspace);

}  // namespace pu::config

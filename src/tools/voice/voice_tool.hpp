// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <memory>
#include <string>

#include <boost/json.hpp>

#include "pu/core/http_client.hpp"
#include "pu/config/agents.hpp"
#include "pu/products/model_binding.hpp"
#include "tools/tool.hpp"

namespace pu::tools {

// Text-to-speech: synthesizes `text` into WAV audio bytes through the endpoint's
// speech route. The model sees the tool as `speak`.
class SpeakTool : public pu::Tool {
 public:
  SpeakTool(const products::ModelBinding& binding,
            std::shared_ptr<pu::http::HttpClient> http);

  std::string Name() const override;
  std::string Description() const override;
  boost::json::value ParametersSchema() const override;
  std::string Execute(const boost::json::value& args, pu::ToolContext& ctx) override;

 private:
  products::ModelBinding binding_;
  std::shared_ptr<pu::http::HttpClient> http_;
};

// Speech-to-text: transcribes base64-encoded audio into text through the endpoint's
// transcription route. The model sees the tool as `transcribe`.
class TranscribeTool : public pu::Tool {
 public:
  TranscribeTool(const products::ModelBinding& binding,
                 const config::TranscriptionConfig& transcription,
                 std::shared_ptr<pu::http::HttpClient> http);

  std::string Name() const override;
  std::string Description() const override;
  boost::json::value ParametersSchema() const override;
  std::string Execute(const boost::json::value& args, pu::ToolContext& ctx) override;

 private:
  products::ModelBinding binding_;
  config::TranscriptionConfig transcription_;
  std::shared_ptr<pu::http::HttpClient> http_;
};

}  // namespace pu::tools
// SPDX-License-Identifier: GPL-3.0-only
#include "tools/voice/voice_tool.hpp"

#include "llm/speech.hpp"
#include "llm/transcribe.hpp"

#include "core/audio.hpp"
#include "pu/core/http_client.hpp"
#include "pu/core/json.hpp"
#include "core/text.hpp"

#include <boost/json.hpp>

#include <string>
#include <utility>
#include <vector>

namespace pu::tools {

namespace {

std::string Base64Encode(const std::string& data) {
  static const std::string digits =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve(data.size() * 4 / 3 + 4);
  std::size_t i = 0;
  while (i < data.size()) {
    std::uint32_t acc = 0;
    int bytes = 0;
    for (int j = 0; j < 3 && i + j < data.size(); ++j) {
      acc = (acc << 8) | static_cast<unsigned char>(data[i + j]);
      ++bytes;
    }
    acc <<= (3 - bytes) * 8;
    for (int j = 3; j > 0; --j) {
      out.push_back(digits[(acc >> (j * 6)) & 0x3F]);
    }
    i += 3;
  }
  const int pad = (3 - (data.size() % 3)) % 3;
  for (int j = 0; j < pad; ++j) out.push_back('=');
  return out;
}

}  // namespace

SpeakTool::SpeakTool(const products::ModelBinding& binding,
                     std::shared_ptr<pu::http::HttpClient> http)
    : binding_(binding), http_(std::move(http)) {}

std::string SpeakTool::Name() const { return "speak"; }

std::string SpeakTool::Description() const {
  return "Synthesize `text` into spoken audio through the model's speech route and return the "
         "WAV waveform as base64. `text` is the text to speak.";
}

boost::json::value SpeakTool::ParametersSchema() const {
  return boost::json::object{
      {"type", "object"},
      {"properties",
       boost::json::object{
           {"text",
            boost::json::object{
                {"type", "string"},
                {"description", "The text to synthesize into speech."},
            }},
       }},
      {"required", boost::json::array{"text"}},
  };
}

std::string SpeakTool::Execute(const boost::json::value& args, pu::ToolContext& /*ctx*/) {
  if (!args.is_object()) {
    return MakeRefusal("speak expects a JSON object");
  }

  const boost::json::object& obj = args.as_object();
  const std::string text =
      json::ValueOrDefault<std::string>(obj, "text", "");
  if (text.empty()) {
    return MakeRefusal("the 'text' parameter cannot be empty");
  }

  const std::string wav =
      llm::Speak(binding_, *http_, text);
  if (wav.empty()) {
    return MakeToolResultJson(true, "", "", 0);
  }

  return MakeToolResultJson(true, Base64Encode(wav), "", 0);
}

TranscribeTool::TranscribeTool(const products::ModelBinding& binding,
                               const config::TranscriptionConfig& transcription,
                               std::shared_ptr<pu::http::HttpClient> http)
    : binding_(binding),
      transcription_(transcription),
      http_(std::move(http)) {}

std::string TranscribeTool::Name() const { return "transcribe"; }

std::string TranscribeTool::Description() const {
  return "Transcribe recorded audio into text through the model's transcription route. "
         "`audio` is base64-encoded audio bytes; `media_type` is the audio MIME type "
         "(e.g. `audio/wav`, `audio/mp3`); `language` is an optional language hint.";
}

boost::json::value TranscribeTool::ParametersSchema() const {
  return boost::json::object{
      {"type", "object"},
      {"properties",
       boost::json::object{
           {"audio",
            boost::json::object{
                {"type", "string"},
                {"description", "Base64-encoded audio bytes to transcribe."},
            }},
           {"media_type",
            boost::json::object{
                {"type", "string"},
                {"description", "The audio MIME type, e.g. audio/wav or audio/mp3."},
            }},
           {"language",
            boost::json::object{
                {"type", "string"},
                {"description", "Optional language hint for transcription."},
            }},
       }},
      {"required", boost::json::array{"audio", "media_type"}},
  };
}

std::string TranscribeTool::Execute(const boost::json::value& args, pu::ToolContext& /*ctx*/) {
  if (!args.is_object()) {
    return MakeRefusal("transcribe expects a JSON object");
  }

  const boost::json::object& obj = args.as_object();
  const std::string audio_b64 =
      json::ValueOrDefault<std::string>(obj, "audio", "");
  if (audio_b64.empty()) {
    return MakeRefusal("the 'audio' parameter cannot be empty");
  }

  const std::string media_type =
      json::ValueOrDefault<std::string>(obj, "media_type", "");
  if (media_type.empty()) {
    return MakeRefusal("the 'media_type' parameter cannot be empty");
  }

  const std::string language =
      json::ValueOrDefault<std::string>(obj, "language", "");

  const std::string audio = pu::core::Base64Decode(audio_b64);
  const std::string transcript =
      llm::Transcribe(binding_, transcription_, *http_, audio, media_type, language);

  return MakeToolResultJson(true, transcript, "", 0);
}

}  // namespace pu::tools
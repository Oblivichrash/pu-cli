// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/tool_result.hpp"
#include "tools/voice/voice_tool.hpp"

#include "pu/llm/speech.hpp"
#include "pu/llm/transcribe.hpp"

#include "pu/core/http_client.hpp"
#include "pu/core/json.hpp"
#include "pu/core/text.hpp"


#include <string>
#include <utility>

namespace pu::tools {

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
    return MakeToolRefusal("speak expects a JSON object");
  }

  const boost::json::object& obj = args.as_object();
  const std::string text =
      json::ValueOrDefault<std::string>(obj, "text", "");
  if (text.empty()) {
    return MakeToolRefusal("the 'text' parameter cannot be empty");
  }

  const std::string wav =
      llm::Speak(binding_, *http_, text);
  if (wav.empty()) {
    return MakeToolResultJson(true, "", "", 0);
  }

  return MakeToolResultJson(true, text::EncodeBase64(wav), "", 0);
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
    return MakeToolRefusal("transcribe expects a JSON object");
  }

  const boost::json::object& obj = args.as_object();
  const std::string audio_b64 =
      json::ValueOrDefault<std::string>(obj, "audio", "");
  if (audio_b64.empty()) {
    return MakeToolRefusal("the 'audio' parameter cannot be empty");
  }

  const std::string media_type =
      json::ValueOrDefault<std::string>(obj, "media_type", "");
  if (media_type.empty()) {
    return MakeToolRefusal("the 'media_type' parameter cannot be empty");
  }

  const std::string language =
      json::ValueOrDefault<std::string>(obj, "language", "");

  const std::string audio = text::DecodeBase64(audio_b64);
  const std::string transcript =
      llm::Transcribe(binding_, transcription_, *http_, audio, media_type, language);

  return MakeToolResultJson(true, transcript, "", 0);
}

}  // namespace pu::tools
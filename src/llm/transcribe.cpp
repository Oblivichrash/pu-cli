// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/transcribe.hpp"

#include "pu/core/http_client.hpp"
#include "pu/core/provider_error.hpp"
#include "pu/llm/protocol_spec.hpp"
#include <system_error>
#include "pu/core/json.hpp"
#include "pu/core/text.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pu::llm {
namespace {

std::string ExtensionFor(std::string_view media_type) {
  if (media_type.ends_with("/wav") || media_type.ends_with("/x-wav") ||
      media_type.ends_with("/wave")) {
    return ".wav";
  }
  if (media_type.ends_with("/mpeg") || media_type.ends_with("/mp3")) return ".mp3";
  if (media_type.ends_with("/flac") || media_type.ends_with("/x-flac")) return ".flac";
  if (media_type.ends_with("/ogg")) return ".ogg";
  if (media_type.ends_with("/webm")) return ".webm";
  return {};
}

std::string Multipart(std::string_view audio, std::string_view filename,
                      std::string_view media_type, const std::string& model,
                      const std::string& language) {
  constexpr std::string_view kBoundary = "pu-transcribe-boundary";

  std::string body;
  const auto field = [&](std::string_view name, const std::string& value) {
    if (value.empty()) return;
    body += "--" + std::string(kBoundary) + "\r\n";
    body += "Content-Disposition: form-data; name=\"" + std::string(name) + "\"\r\n\r\n";
    body += value + "\r\n";
  };
  field("model", model);
  field("language", language);

  body += "--" + std::string(kBoundary) + "\r\n";
  body += "Content-Disposition: form-data; name=\"file\"; filename=\"" + std::string(filename) +
          "\"\r\n";
  body += "Content-Type: " + std::string(media_type) + "\r\n\r\n";
  body.append(audio);
  body += "\r\n--" + std::string(kBoundary) + "--\r\n";
  return body;
}

std::string ReadTranscript(const std::string& body) {
  const std::optional<boost::json::value> parsed = json::TryParse(body);
  if (!parsed) return {};
  const boost::json::object* top = parsed->if_object();
  if (top == nullptr) return {};

  for (const char* key : {"text", "transcript"}) {
    const auto found = top->find(key);
    if (found != top->end() && found->value().is_string()) {
      return std::string(found->value().as_string());
    }
  }
  return {};
}

}  // namespace

std::string Transcribe(const products::ModelBinding& cfg,
                       const products::TranscriptionConfig& transcription,
                       pu::http::HttpClient& http,
                       const std::string& audio, const std::string& media_type,
                       const std::string& language) {
  const std::string address = transcription.address.empty() ? cfg.address : transcription.address;
  std::string_view route = transcription.path;
  if (route.empty() && transcription.address.empty()) {
    route = products::ProductTranscriptionPath(cfg.product);
  }
  if (route.empty()) {
    throw std::system_error{core::provider_errc::not_supported, "no transcription route is configured"};
  }
  if (audio.empty()) return {};

  const std::string model = transcription.model.empty() ? cfg.model : transcription.model;
  const std::string filename = "audio" + ExtensionFor(media_type);
  const std::string body = Multipart(audio, filename, media_type, model, language);

  std::vector<std::string> headers{
      "Content-Type: multipart/form-data; boundary=pu-transcribe-boundary",
  };
  const std::string key = transcription.api_key;
  const std::vector<std::string> auth_headers = core::AuthHeaders(core::BearerAuth(), key);
  headers.insert(headers.end(), auth_headers.begin(), auth_headers.end());

  std::string answer;
  const unsigned status =
      http.PostStream(address + std::string(route), body, headers,
                      [&answer](char* data, size_t total) -> size_t {
                        answer.append(data, total);
                        return total;
                      },
                      CancellationToken::None());

  if (status == 501) {
    throw std::system_error{core::provider_errc::not_supported,
                            answer.empty()
                                ? std::string("the server has no audio model loaded")
                                : std::string(text::Trim(std::string_view(answer)))};
  }
  if (status < 200 || status >= 300) {
    const std::string reason =
        answer.empty() ? "the server answered " + std::to_string(status) : answer;
    const std::error_code kind =
        status == 408 || status == 429 ? std::error_code(core::provider_errc::rate_limited)
        : status >= 500                ? std::error_code(core::provider_errc::provider_unavailable)
                                       : std::error_code(core::provider_errc::provider_refused);
    throw std::system_error{kind, std::string(text::Trim(std::string_view(reason)))};
  }

  const std::string transcript = ReadTranscript(answer);
  return std::string(text::Trim(std::string_view(transcript)));
}

}  // namespace pu::llm

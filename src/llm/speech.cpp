// SPDX-License-Identifier: GPL-3.0-only

#include "pu/llm/speech.hpp"

#include "pu/core/error.hpp"
#include "pu/core/http_client.hpp"
#include "pu/core/json.hpp"
#include "pu/core/text.hpp"
#include "pu/core/provider_error.hpp"
#include "pu/llm/protocol_spec.hpp"
#include "pu/products/model_binding.hpp"


#include <string>
#include <system_error>
#include <vector>

namespace pu::llm {
namespace {

boost::json::object SpeechBody(const products::ModelBinding& cfg, const std::string& text) {
  boost::json::object body;
  body["model"] = cfg.model;
  body["input"] = text;
  if (cfg.speech_voice) body["voice"] = *cfg.speech_voice;
  return body;
}

}  // namespace

std::string Speak(const products::ModelBinding& cfg, pu::http::HttpClient& http,
                  const std::string& text) {
  if (text.empty()) return {};

  const boost::json::object body = SpeechBody(cfg, text);
  std::vector<std::string> headers{
      "Content-Type: application/json",
  };
  const std::vector<std::string> auth_headers =
      core::AuthHeaders(core::BearerAuth(), cfg.api_key.value_or(""));
  headers.insert(headers.end(), auth_headers.begin(), auth_headers.end());

  std::string wav;
  const unsigned status =
      http.PostStream(cfg.SpeechHost() + "/audio/speech",
                      boost::json::serialize(body), headers,
                      [&wav](char* data, size_t total) -> size_t {
                        wav.append(data, total);
                        return total;
                      },
                      CancellationToken::None());

  if (status < 200 || status >= 300) {
    const std::string reason =
        wav.empty() ? "the server answered " + std::to_string(status) : wav;
    const std::error_code kind =
        status == 408 || status == 429 ? std::error_code(core::provider_errc::rate_limited)
        : status == 501                ? std::error_code(core::provider_errc::not_supported)
        : status >= 500                ? std::error_code(core::provider_errc::provider_unavailable)
                                       : std::error_code(core::provider_errc::provider_refused);
    throw std::system_error{kind, std::string(text::Trim(std::string_view(reason)))};
  }
  return wav;
}

}  // namespace pu::llm

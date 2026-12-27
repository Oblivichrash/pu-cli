// SPDX-License-Identifier: GPL-3.0-only
#pragma once



#include <string>

#include "pu/config/agents.hpp"

namespace pu {
namespace http {
class HttpClient;
}  // namespace http
}  // namespace pu

namespace pu::llm {

std::string Transcribe(const products::ModelBinding& cfg,
                       const config::TranscriptionConfig& transcription,
                       pu::http::HttpClient& http,
                       const std::string& audio, const std::string& media_type,
                       const std::string& language = {});

}  // namespace pu::llm

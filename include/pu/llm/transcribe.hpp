// SPDX-License-Identifier: GPL-3.0-only
#pragma once



#include <string>

#include "pu/model/model_binding.hpp"

namespace pu {
namespace http {
class HttpClient;
}  // namespace http
}  // namespace pu

namespace pu::llm {

std::string Transcribe(const model::ModelBinding& cfg, pu::http::HttpClient& http,
                       const std::string& audio, const std::string& media_type,
                       const std::string& language = {});

}  // namespace pu::llm

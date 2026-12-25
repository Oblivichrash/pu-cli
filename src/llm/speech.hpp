// SPDX-License-Identifier: GPL-3.0-only
#pragma once



#include <string>

#include "pu/products/model_binding.hpp"

namespace pu {
namespace http {
class HttpClient;
}  // namespace http
}  // namespace pu

namespace pu::llm {

// Synthesizes speech for `text` through the endpoint's speech route and returns the
// waveform bytes (wav). An empty text answers with no bytes and no request.
std::string Speak(const products::ModelBinding& cfg, pu::http::HttpClient& http,
                  const std::string& text);

}  // namespace pu::llm

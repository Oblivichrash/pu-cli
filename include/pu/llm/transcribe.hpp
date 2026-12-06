// SPDX-License-Identifier: GPL-3.0-only
#pragma once



#include <stdexcept>
#include <string>

#include "pu/model/endpoint.hpp"

namespace pu {
namespace http {
class HttpClient;
}  // namespace http
}  // namespace pu

namespace pu::llm {

class TranscriptionUnavailable : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

class TranscriptionRefused : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

std::string Transcribe(const model::Endpoint& cfg, pu::http::HttpClient& http,
                       const std::string& audio, const std::string& media_type,
                       const std::string& language = {});

}  // namespace pu::llm

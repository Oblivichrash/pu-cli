// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include <optional>
#include <string>
#include <vector>

#include "pu/core/http_client.hpp"
#include "pu/core/sse_parser.hpp"
#include "pu/tools/exit_code.hpp"

namespace pu::tools {

enum class SseFormat { kText, kJson, kRaw };

struct SseOptions {
  std::string url;
  pu::http::HttpMethod method = pu::http::HttpMethod::kGet;
  std::vector<std::string> headers;
  std::optional<std::string> body;
  SseFormat format = SseFormat::kText;
  bool quiet = false;
};

std::string FormatSseEvent(const core::SseEvent& event, const SseOptions& options);

ExitCode RunSse(const SseOptions& options, http::HttpClient& http);

}  // namespace pu::tools

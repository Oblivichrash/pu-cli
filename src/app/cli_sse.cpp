// SPDX-License-Identifier: GPL-3.0-only


#include "pu/app/cli.hpp"

#include "pu/tools/sse_command.hpp"

namespace pu::cli {

std::string FormatSseEvent(const core::SseEvent& event, const SseOptions& options) {
  return tools::FormatSseEvent(event, options);
}

int RunSse(const SseOptions& options, http::HttpClient& http) {
  return static_cast<int>(tools::RunSse(options, http));
}

}  // namespace pu::cli

// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include <optional>
#include <string>
#include <vector>

#include "pu/core/http_client.hpp"
#include "pu/core/sse_parser.hpp"
#include "pu/error/exit_code.hpp"
#include "pu/tools/options.hpp"

#include <span>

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

// The flags `pu sse` and `pu-sse` both take, named once: a flag cannot mean
// one thing in the command and another in the binary beside it.
std::span<const OptionSpec> SseOptionSpecs();

// Reads what was parsed into the options. The URL may come from the flag or
// from the word that follows the command. A usage error is answered by name.
std::optional<int> ReadSseOptions(const boost::program_options::variables_map& vm,
                                  SseOptions& options, std::string_view positional_url,
                                  std::string_view program);

std::string FormatSseEvent(const core::SseEvent& event, const SseOptions& options);

ExitCode RunSse(const SseOptions& options, http::HttpClient& http);

}  // namespace pu::tools

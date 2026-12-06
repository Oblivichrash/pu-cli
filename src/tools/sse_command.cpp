// SPDX-License-Identifier: GPL-3.0-only


#include "pu/tools/sse_command.hpp"

#include <boost/json.hpp>

#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "pu/core/http_client.hpp"
#include "pu/core/platform.hpp"
#include "pu/core/text.hpp"

namespace pu::tools {

std::string FormatSseEvent(const core::SseEvent& event, const SseOptions& options) {
  if (options.format == SseFormat::kJson) {
    boost::json::object out{{"data", event.data}};
    if (!event.event.empty()) out["event"] = event.event;
    if (!event.id.empty()) out["id"] = event.id;
    return boost::json::serialize(out);
  }

  std::ostringstream out;
  if (!options.quiet && (!event.event.empty() || !event.id.empty())) {
    if (!event.event.empty()) out << "event: " << event.event << "  ";
    if (!event.id.empty()) out << "id: " << event.id;
    out << "\n";
  }
  out << event.data;
  return out.str();
}

ExitCode RunSse(const SseOptions& options, http::HttpClient& http) {
  const std::string body = options.body.value_or("");

  bool first = true;
  core::SseParser parser([&](const core::SseEvent& event) {
    if (!first) std::cout << "\n";
    first = false;
    std::cout << FormatSseEvent(event, options) << std::flush;
  });

  try {
    http.StreamRequest(
        options.method, options.url, body, options.headers,
        [&](char* data, size_t size) -> size_t {
          if (options.format == SseFormat::kRaw) {
            std::cout.write(data, static_cast<std::streamsize>(size));
            std::cout.flush();
          } else {
            parser.Feed(data, size);
          }
          return size;
        },
        platform::ShutdownToken());
  } catch (const std::exception& e) {
    if (platform::ShutdownRequested()) {
      if (options.format != SseFormat::kRaw) {
        parser.Finish();
        std::cout << "\n";
      }
      return ExitCode::kInterrupted;
    }
    std::cerr << text::ReadableError(e.what()) << "\n";
    return ExitCode::kProvider;
  }
  if (options.format != SseFormat::kRaw) {
    parser.Finish();
    std::cout << "\n";
  }
  return ExitCode::kOk;
}

}  // namespace pu::tools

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

#include <array>
#include <iostream>
#include <sstream>

namespace pu::tools {

namespace {

constexpr std::array<OptionSpec, 6> kSseOptionSpecs = {{
    {"url", "the endpoint to read (positional as well)", true},
    {"header", "a request header, repeatable: --header 'Authorization: Bearer ...'", true},
    {"post", "ask with POST instead of GET", false},
    {"body", "request body to send; '-' reads it from stdin", true},
    {"format", "text (default), json for one object per event, or raw for the bytes as sent",
     true},
    {"quiet", "in the text shape, print only the data without the event and id line", false},
}};

}  // namespace

std::span<const OptionSpec> SseOptionSpecs() { return kSseOptionSpecs; }

std::optional<int> ReadSseOptions(const boost::program_options::variables_map& vm,
                                  SseOptions& options, std::string_view positional_url,
                                  std::string_view program) {
  if (vm.count("url") > 0) options.url = vm["url"].as<std::string>();
  if (options.url.empty()) options.url = std::string(positional_url);
  if (options.url.empty()) {
    std::cerr << "a URL is needed: " << program << " <url> [options]\n";
    return static_cast<int>(ExitCode::kUsage);
  }

  if (vm.count("header") > 0) options.headers = vm["header"].as<std::vector<std::string>>();

  if (vm.count("body") > 0) {
    const std::string given = vm["body"].as<std::string>();
    if (given == "-") {
      std::ostringstream body;
      body << std::cin.rdbuf();
      options.body = body.str();
    } else {
      options.body = given;
    }
  }

  options.method = vm.count("post") > 0 ? pu::http::HttpMethod::kPost : pu::http::HttpMethod::kGet;

  const std::string format =
      vm.count("format") > 0 ? vm["format"].as<std::string>() : std::string("text");
  if (format == "json") {
    options.format = SseFormat::kJson;
  } else if (format == "raw") {
    options.format = SseFormat::kRaw;
  } else if (format != "text") {
    std::cerr << "--format is text, json or raw, not '" << format << "'\n";
    return static_cast<int>(ExitCode::kUsage);
  }
  options.quiet = vm.count("quiet") > 0;
  return std::nullopt;
}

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

// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/field_capture.hpp"

#include "pu/core/json.hpp"
#include "pu/core/sse_parser.hpp"
#include "llm/protocols/chat_completions/provider.hpp"
#include "pu/llm/projection.hpp"
#include "pu/llm/protocol_spec.hpp"

#include <boost/json.hpp>

#include <algorithm>
#include <fstream>
#include <sstream>

namespace pu::llm {

namespace {

products::Protocol ProtocolOf(const products::ModelBinding& endpoint) { return endpoint.ProtocolId(); }

std::vector<std::string> ProbeHeaders(const products::ModelBinding& endpoint) {
  std::vector<std::string> headers;
  if (std::none_of(headers.begin(), headers.end(), [](const std::string& h) {
        return h.rfind("Content-Type:", 0) == 0;
      })) {
    headers.push_back("Content-Type: application/json");
  }
  const std::string bearer = http::BearerHeader(endpoint.api_key.value_or(""));
  if (!bearer.empty()) headers.push_back(bearer);
  return headers;
}

std::string ProbeBody(const products::ModelBinding& endpoint, const std::string& prompt) {
  return ShapeOf(endpoint.Route()).probe_body(endpoint, prompt);
}

template <typename Fn>
void ForEachFrame(const std::string& raw, Fn&& on_frame) {
  core::SseParser parser([&](const core::SseEvent& event) {
    if (event.data.empty() || event.data == "[DONE]") return;
    if (std::optional<boost::json::value> parsed = json::TryParse(event.data)) {
      on_frame(*parsed);
    }
  });
  parser.SetBareLinesAreEvents(true);
  parser.Feed(raw);
  parser.Finish();
}

void CollectReplyKeys(const boost::json::value& frame, products::Protocol protocol,
                      std::map<std::string, std::set<std::string>>& keys) {
  ForEachReplyKeyAtPath(
      frame, protocol,
      [&keys](std::string_view path, std::string_view key) {
        keys[std::string(path)].insert(std::string(key));
      });
}

}  // namespace

FieldCapture CaptureFields(const products::ModelBinding& endpoint, pu::http::HttpClient& http,
                        const std::string& prompt, const std::optional<std::string>& raw_path) {
  FieldCapture report;
  report.product = products::ProductName(endpoint.product);
  report.address = endpoint.address;
  report.model = endpoint.model;

  std::string raw;
  report.http_status =
      http.PostStream(endpoint.address + std::string(ShapeOf(endpoint.Route()).endpoint_path),
                      ProbeBody(endpoint, prompt), ProbeHeaders(endpoint),
                      [&](char* ptr, size_t total) -> size_t {
                        raw.append(ptr, total);
                        return total;
                      },
                      CancellationToken::None());
  report.bytes = raw.size();

  if (raw_path && !raw_path->empty()) {
    std::ofstream out(*raw_path, std::ios::binary);
    out.write(raw.data(), static_cast<std::streamsize>(raw.size()));
  }

  const products::Protocol protocol = ProtocolOf(endpoint);
  ForEachFrame(raw, [&](const boost::json::value& frame) {
    ++report.frames;
    CollectReplyKeys(frame, protocol, report.keys);
  });
  report.stream_parsed = report.frames > 0;
  if (!report.stream_parsed) {
    report.error = raw.empty() ? "the product answered no bytes"
                               : "no frame of " + std::to_string(raw.size()) + " bytes parsed";
  }
  return report;
}

std::string FormatFieldCapture(const FieldCapture& report) {
  std::ostringstream out;
  out << "product: " << report.product << "  address: " << report.address
      << "  model: " << report.model << "\n";
  out << "http " << report.http_status << "  bytes: " << report.bytes
      << "  frames parsed: " << report.frames << "\n";

  if (!report.stream_parsed) {
    out << "\n" << report.error << "\n";
    return out.str();
  }

  for (const auto& [level, names] : report.keys) {
    out << level << " : ";
    bool first = true;
    for (const std::string& name : names) {
      if (!first) out << ", ";
      out << name;
      first = false;
    }
    out << "\n";
  }
  return out.str();
}

}  // namespace pu::llm

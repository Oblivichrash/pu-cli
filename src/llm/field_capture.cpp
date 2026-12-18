// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/field_capture.hpp"


#include "pu/core/json.hpp"
#include "pu/core/sse_parser.hpp"
#include "pu/llm/model_listing.hpp"
#include "llm/protocols/chat_completions/provider.hpp"
#include "pu/llm/projection.hpp"
#include "pu/llm/protocol_spec.hpp"

#include <boost/json.hpp>

#include <algorithm>
#include <fstream>
#include <sstream>

namespace pu::llm {

namespace {

model::Protocol ProtocolOf(const model::ModelBinding& endpoint) { return endpoint.ProtocolId(); }

std::vector<std::string> ProbeHeaders(const model::ModelBinding& endpoint,
                                     const std::vector<std::string>& extra = {}) {
  std::vector<std::string> headers = extra;
  if (headers.empty()) {
    const model::RouteSpec& route = endpoint.Route();
    headers = route.listing_headers ? route.listing_headers() : ShapeOf(route).listing_headers();
  }
  if (std::none_of(headers.begin(), headers.end(), [](const std::string& h) {
        return h.rfind("Content-Type:", 0) == 0;
      })) {
    headers.push_back("Content-Type: application/json");
  }
  const std::string bearer = http::BearerHeader(endpoint.api_key.value_or(""));
  if (!bearer.empty()) headers.push_back(bearer);
  return headers;
}

std::string ProbeBody(const model::ModelBinding& endpoint, const std::string& prompt) {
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

void CollectReplyKeys(const boost::json::value& frame, model::Protocol protocol,
                      std::map<std::string, std::set<std::string>>& keys) {
  ForEachReplyKeyAtPath(
      frame, protocol,
      [&keys](std::string_view path, std::string_view key) {
        keys[std::string(path)].insert(std::string(key));
      });
}

}  // namespace

FieldCapture CaptureFields(const model::ModelBinding& endpoint, pu::http::HttpClient& http,
                        const std::string& prompt, const std::optional<std::string>& raw_path) {
  FieldCapture report;
  report.product = model::ProductName(endpoint.product);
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
                      nullptr);
  report.bytes = raw.size();

  if (raw_path && !raw_path->empty()) {
    std::ofstream out(*raw_path, std::ios::binary);
    out.write(raw.data(), static_cast<std::streamsize>(raw.size()));
  }

  const model::Protocol protocol = ProtocolOf(endpoint);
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

namespace {

void CollectListingKeys(const boost::json::value& entry, std::map<std::string, std::set<std::string>>& keys) {
  const boost::json::object* obj = entry.if_object();
  if (obj == nullptr) return;
  for (const auto& member : *obj) {
    keys["entry"].insert(std::string(member.key()));
    if (member.value().is_object()) {
      for (const auto& nested : member.value().as_object()) {
        keys["entry." + std::string(member.key())].insert(std::string(nested.key()));
      }
    }
  }
}

}  // namespace

ListingReport ProbeListing(const model::ModelBinding& endpoint, pu::http::HttpClient& http) {
  ListingReport report;
  report.product = model::ProductName(endpoint.product);

  const std::optional<model::ListingTarget> target = ListingTargetForProduct(endpoint);
  if (!target) {
    report.error = "no listing is known for product " + report.product;
    return report;
  }
  report.url = target->url;

  const http::Response response = http.Get(target->url, ProbeHeaders(endpoint));
  report.http_status = response.status;
  report.bytes = response.body.size();

  const std::optional<boost::json::value> answer = json::TryParse(response.body);
  if (!answer) {
    report.error = "the answer does not parse as JSON";
    return report;
  }
  const boost::json::value& parsed = *answer;
  report.parsed = true;

  const boost::json::object* top = parsed.if_object();
  if (top != nullptr) {
    for (const auto& member : *top) {
      report.keys["top-level"].insert(std::string(member.key()));
      if (member.value().is_object()) {
        for (const auto& nested : member.value().as_object()) {
          report.keys["top-level." + std::string(member.key())].insert(std::string(nested.key()));
        }
      }
    }
  }

  const boost::json::array* entries = nullptr;
  const boost::json::object* search = top;
  if (top != nullptr) {
    if (const auto data = top->find("data");
        data != top->end() && data->value().is_object()) {
      search = &data->value().as_object();
    }
  }
  if (search != nullptr) {
    for (const std::string& key : {target->shape.container, target->shape.id_key}) {
      if (key.empty()) continue;
      const auto it = search->find(key);
      if (it == search->end() || !it->value().is_array() || it->value().as_array().empty()) {
        continue;
      }
      entries = &it->value().as_array();
      report.entries = entries->size();
      for (const auto& entry : *entries) CollectListingKeys(entry, report.keys);
    }
  }

  const auto present = [&report](const std::string& field) {
    for (const auto& [level, names] : report.keys) {
      if (names.count(field) != 0) return true;
    }
    return false;
  };
  const auto expect = [&](const std::string& field) {
    if (!field.empty() && !present(field)) report.shape_fields_absent.emplace_back(field);
  };
  expect(target->shape.id_key);
  expect(target->shape.supports_tools);
  expect(target->shape.supports_images);
  expect(target->shape.supports_reasoning);
  expect(target->shape.only_reasoning);
  expect(target->shape.efforts_key);
  expect(target->shape.max_input_tokens);
  expect(target->shape.credits);
  return report;
}

std::string FormatListingReport(const ListingReport& report) {
  std::ostringstream out;
  out << "product: " << report.product << "  listing: " << report.url << "\n";
  if (!report.error.empty()) {
    out << "http " << report.http_status << "  " << report.error << "\n";
    return out.str();
  }
  out << "http " << report.http_status << "  bytes: " << report.bytes
      << "  entries: " << report.entries << "\n";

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

  if (!report.shape_fields_absent.empty()) {
    out << "\nfields the catalogue shape reads that this listing never sent:\n";
    for (const std::string& field : report.shape_fields_absent) {
      out << "  " << field << "\n";
    }
    out << "a shape for this product names these differently, or drops them\n";
  }
  return out.str();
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

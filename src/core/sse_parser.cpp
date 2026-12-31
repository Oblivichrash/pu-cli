// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/sse_parser.hpp"

#include <cstdlib>
#include <string_view>
#include <utility>

#include "pu/core/text.hpp"

namespace pu::core {

namespace {

void SplitField(std::string_view line, std::string_view& field, std::string_view& value) {
  const std::size_t colon = line.find(':');
  if (colon == std::string_view::npos) {
    field = line;
    value = {};
    return;
  }
  field = line.substr(0, colon);
  value = line.substr(colon + 1);
  if (!value.empty() && value.front() == ' ') value.remove_prefix(1);
}

bool StartsAField(std::string_view line) {
  for (std::string_view field : {"data", "event", "id", "retry"}) {
    if (line.size() <= field.size()) continue;
    if (line.substr(0, field.size()) != field) continue;
    if (line[field.size()] == ':') return true;
  }
  return false;
}

bool ParsesAsOneValue(const std::string& data) {
  if (data.empty()) return false;
  if (data == "[DONE]") return true;
  boost::system::error_code ec;
  boost::json::parse(data, ec);
  return !ec;
}

}  // namespace

SseParser::SseParser(EventCallback on_event) : on_event_(std::move(on_event)) {}

void SseParser::Feed(const char* data, size_t len) {
  buffer_.append(data, len);
  while (true) {
    const std::size_t newline = buffer_.find('\n');
    if (newline == std::string::npos) break;

    std::string line = buffer_.substr(0, newline);
    if (!line.empty() && line.back() == '\r') line.pop_back();

    if (text::EndsWithPartialSequence(line)) break;

    buffer_.erase(0, newline + 1);
    HandleLine(line);
  }
}

void SseParser::HandleLine(std::string_view line) {
  if (line.empty()) {
    Dispatch();
    return;
  }
  if (line.front() == ':') return;  // a comment, which a server uses to keep the socket alive

  if (bare_lines_are_events_ && !StartsAField(line)) {
    SseEvent event;
    event.data = line;
    if (on_event_) on_event_(event);
    return;
  }

  std::string_view field;
  std::string_view value;
  SplitField(line, field, value);

  if (field == "data") {
    if (has_data_ && PendingIsComplete()) Dispatch();
    if (has_data_) pending_.data += '\n';
    pending_.data.append(value);
    has_data_ = true;
    return;
  }
  if (field == "event") {
    pending_.event.assign(value);
    return;
  }
  if (field == "id") {
    pending_.id.assign(value);
    return;
  }
  if (field == "retry") {
    return;
  }
}

bool SseParser::PendingIsComplete() const { return ParsesAsOneValue(pending_.data); }

void SseParser::Dispatch() {
  const bool carried = has_data_;
  has_data_ = false;
  SseEvent event = std::move(pending_);
  pending_ = SseEvent{};
  if (!carried) return;
  if (on_event_) on_event_(event);
}

void SseParser::Finish() {
  if (!buffer_.empty()) {
    std::string line = buffer_;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    buffer_.clear();
    if (!text::EndsWithPartialSequence(line)) HandleLine(line);
  }
  Dispatch();
}

}  // namespace pu::core

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <functional>
#include <string>

#include <boost/json.hpp>

namespace pu::core {

struct SseEvent {
  std::string event;
  std::string id;
  std::string data;
};

class SseParser {
 public:
  using EventCallback = std::function<void(const SseEvent&)>;

  explicit SseParser(EventCallback on_event);

  void SetBareLinesAreEvents(bool enabled) { bare_lines_are_events_ = enabled; }

  void Feed(const char* data, size_t len);
  void Feed(const std::string& text) { Feed(text.data(), text.size()); }

  void Finish();

 private:
  void HandleLine(std::string_view line);
  void Dispatch();
  bool PendingIsComplete() const;

  EventCallback on_event_;

  std::string buffer_;
  bool bare_lines_are_events_ = false;
  SseEvent pending_;
  bool has_data_ = false;
};

}  // namespace pu::core

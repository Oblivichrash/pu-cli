// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/upstream_failure.hpp"

#include "pu/core/json.hpp"

#include <algorithm>
#include <charconv>
#include <string_view>

namespace pu::llm {
namespace {

std::string AsText(const boost::json::value* value) {
  if (value == nullptr) return {};
  if (value->is_string()) return boost::json::value_to<std::string>(*value);
  if (value->is_number()) return std::string(boost::json::serialize(*value));
  return {};
}

const boost::json::value* FindBusinessValue(const boost::json::value& j, std::string_view key) {
  const boost::json::object* obj = j.if_object();
  if (obj == nullptr) return nullptr;
  if (const auto it = obj->find(key); it != obj->end() && !it->value().is_null()) {
    const std::string found = AsText(&it->value());
    if (!(key == "code" && found == "0")) return &it->value();
  }
  for (const boost::json::string_view parent : {"data", "error", "response"}) {
    const auto nested = obj->find(parent);
    if (nested == obj->end()) continue;
    if (nested->value().is_object()) {
      if (const boost::json::value* found = FindBusinessValue(nested->value(), key);
          found != nullptr) {
        return found;
      }
    } else if (nested->value().is_array()) {
      for (const auto& item : nested->value().as_array()) {
        if (const boost::json::value* found = FindBusinessValue(item, key); found != nullptr) {
          return found;
        }
      }
    }
  }
  return nullptr;
}

std::optional<std::chrono::milliseconds> ParseSeconds(const std::string& text) {
  unsigned long long seconds = 0;
  const char* begin = text.data();
  const char* end = begin + text.size();
  const auto parsed = std::from_chars(begin, end, seconds);
  if (parsed.ec != std::errc{} || parsed.ptr != end) return std::nullopt;
  return std::chrono::milliseconds{static_cast<long long>(seconds) * 1000};
}

}  // namespace

UpstreamFailure ParseUpstreamFailure(const std::string& body) {
  UpstreamFailure out;
  if (body.empty()) return out;
  const std::optional<boost::json::value> parsed = json::TryParse(body);
  if (!parsed) return out;

  out.code = AsText(FindBusinessValue(*parsed, "code"));
  out.message = json::UserFacingError(*parsed);
  if (out.message.empty()) {
    for (const boost::json::string_view key : {"message", "msg"}) {
      if (const boost::json::value* found = FindBusinessValue(*parsed, key);
          found != nullptr && found->is_string()) {
        out.message = boost::json::value_to<std::string>(*found);
        break;
      }
    }
  }
  for (const boost::json::string_view parent : {"data", "error", "response", ""}) {
    const boost::json::value* scope = &*parsed;
    if (!parent.empty()) {
      const boost::json::object* obj = parsed->if_object();
      if (obj == nullptr) continue;
      const auto it = obj->find(parent);
      if (it == obj->end()) continue;
      scope = &it->value();
    }
    for (const boost::json::string_view key : {"retry_after", "retryAfter", "wait_seconds"}) {
      if (const boost::json::value* value = FindBusinessValue(*scope, key); value != nullptr) {
        if (auto wait = ParseSeconds(AsText(value)); wait.has_value()) {
          out.retry_after = wait;
          return out;
        }
      }
    }
  }
  return out;
}

bool RepeatableBusinessCode(std::string_view code) {
  static constexpr std::string_view kCodes[] = {
      "14003", "6001", "6002", "6005", "6006", "6020",
  };
  return std::find(std::begin(kCodes), std::end(kCodes), code) != std::end(kCodes);
}

bool RefusalBusinessCode(std::string_view code) {
  static constexpr std::string_view kCodes[] = {
      "6021", "6022", "6004", "11128", "11140", "12153",
  };
  return std::find(std::begin(kCodes), std::end(kCodes), code) != std::end(kCodes);
}

bool ContextOverflowCode(std::string_view code) {
  static constexpr std::string_view kCodes[] = {"11115"};
  return std::find(std::begin(kCodes), std::end(kCodes), code) != std::end(kCodes);
}

}  // namespace pu::llm

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/json.hpp>

#include <array>
#include <charconv>
#include <cstddef>
#include <exception>
#include <initializer_list>
#include <optional>
#include <string>
#include <spdlog/spdlog.h>

#include <string_view>
#include <utility>
#include <vector>

namespace pu {
namespace json {

using value = boost::json::value;
using object = boost::json::object;
using array = boost::json::array;
using string = boost::json::string;

using boost::json::parse;
using boost::json::serialize;

// What a value actually is, for the warning a type mismatch raises. A product that changes a
// field's shape is a fact worth seeing; a field that is simply absent is not.
inline const char* KindName(const value& j) {
  if (j.is_null()) return "null";
  if (j.is_bool()) return "a bool";
  if (j.is_number()) return "a number";
  if (j.is_string()) return "a string";
  if (j.is_array()) return "an array";
  if (j.is_object()) return "an object";
  return "a value";
}

inline value ObjectValue(object obj) {
  return value(std::move(obj));
}

template <class T>
T ValueOrDefault(const value& j, boost::json::string_view key, const T& def) {
  const object* obj = j.if_object();
  if (!obj) return def;
  auto it = obj->find(key);
  // An explicit null is the product's way of writing "not this turn": it reads as absent,
  // quietly. A value of the wrong shape is a change on the wire, and it is named.
  if (it == obj->end() || it->value().is_null()) return def;
  try {
    return boost::json::value_to<T>(it->value());
  } catch (const std::exception&) {
    spdlog::warn("field '{}' carries {} and is read as another type; it is not used",
                 std::string(key), KindName(it->value()));
    return def;
  }
}

inline std::string ValueOrDefault(const value& j, boost::json::string_view key, const char* def) {
  return ValueOrDefault<std::string>(j, key, std::string(def));
}

inline bool HasKey(const value& j, boost::json::string_view key) {
  const object* obj = j.if_object();
  return obj != nullptr && obj->contains(key);
}

inline object Keep(const object& from, std::initializer_list<boost::json::string_view> keys) {
  object kept;
  for (const boost::json::string_view key : keys) {
    const auto found = from.find(key);
    if (found != from.end()) kept[key] = found->value();
  }
  return kept;
}

inline std::optional<value> TryParse(std::string_view text) {
  boost::system::error_code ec;
  value parsed = boost::json::parse(text, ec);
  if (ec) return std::nullopt;
  return parsed;
}

template <class T>
std::optional<T> OptionalOrDefault(const value& j, boost::json::string_view key) {
  if (!HasKey(j, key) || j.at(key).is_null()) return std::nullopt;
  try {
    return boost::json::value_to<T>(j.at(key));
  } catch (const std::exception&) {
    spdlog::warn("field '{}' carries {} and is read as another type; it is not used",
                 std::string(key), KindName(j.at(key)));
    return std::nullopt;
  }
}

inline std::vector<std::string> StringArrayOrEmpty(const value& j, boost::json::string_view key) {
  std::vector<std::string> out;
  if (!HasKey(j, key)) return out;
  const array* items = j.at(key).if_array();
  if (items == nullptr) return out;
  out.reserve(items->size());
  for (const value& item : *items) {
    if (item.is_string()) {
      out.push_back(boost::json::value_to<std::string>(item));
    } else {
      spdlog::warn("array '{}' carries an item that is {} ; it is skipped", std::string(key),
                   KindName(item));
    }
  }
  return out;
}

inline std::string ErrorMessage(const value& j) {
  const object* obj = j.if_object();
  if (obj == nullptr) return {};

  if (auto it = obj->find("error"); it != obj->end()) {
    if (it->value().is_string()) return boost::json::value_to<std::string>(it->value());
    const std::string inner = ValueOrDefault<std::string>(it->value(), "message", "");
    if (!inner.empty()) return inner;
  }
  const std::string message = ValueOrDefault<std::string>(j, "message", "");
  if (!message.empty()) return message;
  return ValueOrDefault<std::string>(j, "msg", "");
}

inline std::string DisplayMessage(const value& j) {
  const object* obj = j.if_object();
  if (obj == nullptr) return {};

  const auto it = obj->find("displayMsg");
  if (it == obj->end()) return {};
  if (it->value().is_string()) return boost::json::value_to<std::string>(it->value());
  return ValueOrDefault<std::string>(it->value(), "en", "");
}

inline std::string UserFacingError(const value& j) {
  const std::string display = DisplayMessage(j);
  if (!display.empty()) return display;
  return ErrorMessage(j);
}

inline void AppendPretty(const value& jv, std::string& out, int depth, int indent) {
  std::string pad(static_cast<std::size_t>(depth) * static_cast<std::size_t>(indent), ' ');
  std::string member_pad(static_cast<std::size_t>(depth + 1) * static_cast<std::size_t>(indent),
                         ' ');
  if (jv.is_object()) {
    const object& o = jv.as_object();
    if (o.empty()) {
      out += "{}";
      return;
    }
    out += "{\n";
    bool first = true;
    for (const auto& kv : o) {
      if (!first) out += ",\n";
      first = false;
      out += member_pad;
      out += boost::json::serialize(boost::json::string(kv.key()));
      out += ": ";
      AppendPretty(kv.value(), out, depth + 1, indent);
    }
    out += "\n" + pad + "}";
  } else if (jv.is_array()) {
    const array& a = jv.as_array();
    if (a.empty()) {
      out += "[]";
      return;
    }
    out += "[\n";
    bool first = true;
    for (const value& item : a) {
      if (!first) out += ",\n";
      first = false;
      out += member_pad;
      AppendPretty(item, out, depth + 1, indent);
    }
    out += "\n" + pad + "]";
  } else if (jv.is_double()) {
    std::array<char, 64> buffer{};
    const auto written =
        std::to_chars(buffer.data(), buffer.data() + buffer.size(), jv.as_double());
    out.append(buffer.data(), written.ptr);
  } else {
    out += boost::json::serialize(jv);
  }
}

inline std::string PrettyPrint(const value& jv, int indent = 2) {
  std::string out;
  AppendPretty(jv, out, 0, indent);
  return out;
}

}  // namespace json
}  // namespace pu

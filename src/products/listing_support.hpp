// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// Listing helpers shared by the product-side listers and catalogue readers.
// Not a public header; include "products/catalogue.hpp" for the lister classes.

#include "pu/core/http_client.hpp"
#include "pu/core/json.hpp"
#include "pu/core/text.hpp"
#include "pu/core/auth.hpp"
#include "pu/core/provider_error.hpp"
#include "pu/products/model_listing.hpp"
#include "pu/products/reasoning.hpp"


#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <vector>

#include <spdlog/spdlog.h>

namespace pu::products {

inline const boost::json::value* Field(const boost::json::object& object, const std::string& name) {
  if (name.empty()) return nullptr;
  const auto it = object.find(name);
  return it == object.end() ? nullptr : &it->value();
}

inline std::optional<bool> OptionalBoolField(const boost::json::object& object,
                                              const std::string& name) {
  const boost::json::value* value = Field(object, name);
  if (value == nullptr || !value->is_bool()) return std::nullopt;
  return value->as_bool();
}

inline std::string StringField(const boost::json::object& object, const std::string& name) {
  const boost::json::value* value = Field(object, name);
  return value != nullptr && value->is_string() ? boost::json::value_to<std::string>(*value)
                                                : std::string{};
}

inline std::optional<int> OptionalIntField(const boost::json::object& object,
                                            const std::string& name) {
  const boost::json::value* value = Field(object, name);
  if (value == nullptr || !value->is_int64()) return std::nullopt;
  return static_cast<int>(value->as_int64());
}

inline std::vector<std::string> ReadStrings(const boost::json::value& array) {
  if (!array.is_array()) return {};
  std::vector<std::string> values;
  for (const auto& entry : array.as_array()) {
    if (entry.is_string()) values.push_back(boost::json::value_to<std::string>(entry));
  }
  return values;
}

inline Capabilities ReadCapabilities(const boost::json::object& entry,
                                            const CatalogShape& shape,
                                            const ReasoningDialect& dialect) {
  Capabilities caps;
  caps.supports_tools = OptionalBoolField(entry, shape.supports_tools);
  caps.supports_images = OptionalBoolField(entry, shape.supports_images);
  caps.supports_structured_output = OptionalBoolField(entry, shape.supports_structured_output);
  caps.supports_thinking = OptionalBoolField(entry, shape.supports_thinking);
  caps.max_input_tokens = OptionalIntField(entry, shape.max_input_tokens);
  caps.credits = StringField(entry, shape.credits);
  if (!shape.supported_endpoints.empty()) {
    if (const boost::json::value* endpoints = Field(entry, shape.supported_endpoints);
        endpoints != nullptr) {
      caps.supported_endpoints = ReadStrings(*endpoints);
    }
  }

  std::vector<std::string> native_levels;
  if (const boost::json::value* efforts = Field(entry, shape.efforts_key);
      efforts != nullptr) {
    native_levels = ReadStrings(*efforts);
  }
  const std::optional<bool> supports_reasoning =
      OptionalBoolField(entry, shape.supports_reasoning);
  const std::optional<bool> only_reasoning =
      OptionalBoolField(entry, shape.only_reasoning);
  if (supports_reasoning.value_or(false) || only_reasoning.value_or(false) ||
      !native_levels.empty()) {
    ReasoningSupport reasoning;
    reasoning.requires_level = only_reasoning.value_or(false);
    for (const std::string& native : native_levels) {
      const std::optional<ReasoningEffort> effort =
          CanonicalEffort(dialect, native);
      if (!effort) continue;
      reasoning.levels.push_back(*effort);
      if (*effort == ReasoningEffort::kOff) reasoning.can_disable = true;
    }
    caps.reasoning = std::move(reasoning);
  }
  return caps;
}

inline boost::json::value ParseListing(const std::string& url, http::HttpClient& http,
                                       const std::vector<std::string>& headers) {
  const std::string body = http.Get(url, headers).body;
  if (body.empty()) return nullptr;
  std::optional<boost::json::value> parsed = json::TryParse(body);
  if (!parsed) {
    throw std::system_error{core::provider_errc::bad_response,
                            "Model listing from " + url + " does not parse as JSON"};
  }
  return std::move(*parsed);
}

inline std::string TopLevelKeys(const boost::json::value& parsed) {
  const boost::json::object* obj = parsed.if_object();
  if (obj == nullptr) return "(not a JSON object)";

  const std::string keys = text::Join(*obj, ", ",
                                      [](const boost::json::key_value_pair& member) {
                                        return std::string(member.key());
                                      });
  return keys.empty() ? "(an empty object)" : keys;
}

inline const boost::json::array* ArrayAt(const boost::json::value& parsed, const std::string& key) {
  if (!parsed.is_object()) return nullptr;
  const auto it = parsed.as_object().find(key);
  if (it == parsed.as_object().end() || !it->value().is_array()) return nullptr;
  return &it->value().as_array();
}

inline void FillDisplay(const CatalogShape& shape, ModelEntry& entry) {
  const boost::json::object* fields = entry.raw.if_object();
  if (fields == nullptr) return;
  const std::string name_key = shape.name_key.empty() ? "name" : shape.name_key;
  const std::vector<std::string> description_keys = shape.description_keys.empty()
      ? std::vector<std::string>{"descriptionZh", "descriptionEn"}
      : shape.description_keys;
  std::vector<std::string> parts;
  if (const auto it = fields->find(name_key);
      it != fields->end() && it->value().is_string()) {
    std::string name = boost::json::value_to<std::string>(it->value());
    if (!name.empty() && name != entry.id) parts.push_back(std::move(name));
  }
  if (!entry.caps.credits.empty()) parts.push_back(entry.caps.credits);
  if (entry.caps.max_input_tokens.value_or(0) > 0) {
    parts.push_back(std::to_string(*entry.caps.max_input_tokens) + " in");
  }
  if (!parts.empty()) {
    entry.label = entry.id + " - " + parts.front();
    for (std::size_t i = 1; i < parts.size(); ++i) entry.label += " * " + parts[i];
  }
  for (const std::string& key : description_keys) {
    if (const auto it = fields->find(key); it != fields->end() && it->value().is_string()) {
      entry.summary = boost::json::value_to<std::string>(it->value());
      break;
    }
  }
}

inline std::vector<std::string> UnreadKeys(const CatalogShape& shape,
                                           const std::vector<ModelEntry>& models) {
  std::map<std::string, int> seen;
  for (const ModelEntry& model : models) {
    if (const boost::json::object* fields = model.raw.if_object()) {
      for (const auto& member : *fields) seen[member.key()] += 1;
    }
  }
  std::set<std::string> read = {"id"};
  for (const std::string* key : {&shape.container, &shape.id_key, &shape.nested,
                                 &shape.model_type, &shape.supports_tools, &shape.supports_images,
                                 &shape.supports_structured_output, &shape.supports_thinking,
                                 &shape.supports_reasoning, &shape.only_reasoning,
                                 &shape.efforts_key,
                                 &shape.max_input_tokens, &shape.context_window,
                                 &shape.supported_endpoints, &shape.credits}) {
    if (!key->empty()) read.insert(*key);
  }
  std::vector<std::string> unread;
  for (const auto& [key, count] : seen) {
    if (!read.contains(key)) unread.push_back(key + " (" + std::to_string(count) + ")");
  }
  return unread;
}

inline std::string JoinKeys(const std::vector<std::string>& keys) {
  std::string joined;
  for (const std::string& key : keys) {
    if (!joined.empty()) joined += ", ";
    joined += key;
  }
  return joined;
}

inline std::vector<ModelEntry> ReadFlat(const boost::json::value& parsed,
                                 const CatalogShape& shape,
                                 const ReasoningDialect& dialect,
                                 const std::string& url) {
  const boost::json::object* obj = parsed.if_object();
  std::optional<boost::json::array> container;
  if (obj != nullptr) {
    if (const auto it = obj->find(shape.container); it != obj->end()) {
      if (it->value().is_array()) container = it->value().as_array();
      if (it->value().is_null()) container = boost::json::array{};
    }
  }
  if (!container) {
    throw std::system_error{core::provider_errc::bad_response,
                            "Model listing from " + url + " carries no \"" + shape.container +
                                "\" array; its top-level keys were: " + TopLevelKeys(parsed)};
  }

  std::vector<ModelEntry> models;
  for (const auto& entry : *container) {
    if (!entry.is_object()) continue;
    const auto& fields = entry.as_object();
    const std::string id = StringField(fields, shape.id_key);
    if (id.empty()) continue;
    const std::string model_type = StringField(fields, shape.model_type);
    if (!model_type.empty() &&
        std::find(shape.excluded_model_types.begin(), shape.excluded_model_types.end(),
                  model_type) != shape.excluded_model_types.end()) {
      continue;
    }
    Capabilities caps = ReadCapabilities(fields, shape, dialect);
    if (!shape.excluded_endpoints.empty()) {
      bool excluded = false;
      for (const std::string& endpoint : caps.supported_endpoints) {
        if (std::find(shape.excluded_endpoints.begin(), shape.excluded_endpoints.end(),
                      endpoint) != shape.excluded_endpoints.end()) {
          excluded = true;
          break;
        }
      }
      if (excluded) continue;
    }
    if (!caps.max_input_tokens || *caps.max_input_tokens == 0) {
      caps.max_input_tokens = OptionalIntField(fields, shape.context_window);
    }
    ModelEntry model{id, std::move(caps), {}, {}, entry};
    FillDisplay(shape, model);
    models.push_back(std::move(model));
  }
  const std::vector<std::string> unread = UnreadKeys(shape, models);
  if (!unread.empty()) {
    spdlog::debug("catalogue fields nothing reads at {}: {}", url, JoinKeys(unread));
  }
  return models;
}

inline boost::json::value FetchListing(std::string_view url, const std::string& api_key,
                                       const std::vector<std::string>& headers,
                                       http::HttpClient& http,
                                       const core::AuthSpec& auth = core::BearerAuth()) {
  std::vector<std::string> all = headers;
  const std::vector<std::string> auth_headers = core::AuthHeaders(auth, api_key);
  all.insert(all.end(), auth_headers.begin(), auth_headers.end());
  return ParseListing(std::string(url), http, all);
}

}  // namespace pu::products

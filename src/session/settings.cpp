// SPDX-License-Identifier: GPL-3.0-only
#include "pu/session/error.hpp"
#include <system_error>
#include "session/settings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <ranges>
#include <string_view>


#include "pu/core/json.hpp"
#include "pu/core/text.hpp"

namespace pu::session {

namespace {

namespace json = pu::json;

using Reader = std::function<boost::json::value(const boost::json::value&)>;
using Writer = std::function<boost::json::value(const model::ModelBinding&)>;
using Applier = std::function<void(InForce&, const boost::json::value&)>;

struct Setting {
  const char* name;
  const char* type;
  Reader read;
  Writer agent_value;
  Applier apply;
};

boost::json::value ReadThinking(const boost::json::value& raw) {
  const std::string name = raw.is_string() ? boost::json::value_to<std::string>(raw) : "";
  if (name == "default") {
    throw std::system_error{session::errc::invalid_value,
                            "thinking 'default' is not a level; use 'auto'"};
  }
  if (name == "auto") return boost::json::value{};  // clears the override
  return boost::json::string(name);
}

boost::json::value ReadTemperature(const boost::json::value& raw) {
  double value = 0;
  if (raw.is_double()) {
    value = raw.as_double();
  } else if (raw.is_int64()) {
    value = static_cast<double>(raw.as_int64());
  } else {
    throw std::system_error{session::errc::invalid_value, "temperature must be a number"};
  }
  if (value < 0.0 || value > 2.0) throw std::system_error{session::errc::invalid_value, "temperature must be between 0 and 2"};
  return value;
}

boost::json::value ReadMaxTokens(const boost::json::value& raw) {
  if (!raw.is_int64()) throw std::system_error{session::errc::invalid_value, "max_tokens must be a whole number"};
  const auto value = raw.as_int64();
  if (value < 1 || value > 1000000) {
    throw std::system_error{session::errc::invalid_value, "max_tokens must be between 1 and 1000000"};
  }
  return value;
}

const std::array<Setting, 3>& Table() {
  static const std::array<Setting, 3> kSettings{{
      {"thinking", "enum", &ReadThinking,
       [](const model::ModelBinding& endpoint) { return boost::json::value(endpoint.Thinking()); },
       [](InForce& in_force, const boost::json::value& value) {
         // A level belongs to the model, so it is only held where this route
         // asks for one; the messages route thinks through a budget instead.
         if (model::RouteNamesKey(in_force.model_binding, "thinking")) {
           in_force.model_binding.route_values["thinking"] = value;
         }
       }},
      {"temperature", "float", &ReadTemperature,
       [](const model::ModelBinding& endpoint) {
         return boost::json::value(static_cast<double>(endpoint.temperature));
       },
       [](InForce& in_force, const boost::json::value& value) {
         in_force.model_binding.temperature = value.is_double()
                                            ? static_cast<float>(value.as_double())
                                            : static_cast<float>(value.as_int64());
       }},
      {"max_tokens", "int", &ReadMaxTokens,
       [](const model::ModelBinding& endpoint) {
         return endpoint.max_tokens ? boost::json::value(*endpoint.max_tokens) : boost::json::value();
       },
       [](InForce& in_force, const boost::json::value& value) {
         in_force.model_binding.max_tokens = static_cast<int>(value.as_int64());
       }},
  }};
  return kSettings;
}

const Setting* FindSetting(std::string_view name) {
  for (const Setting& setting : Table()) {
    if (name == setting.name) return &setting;
  }
  return nullptr;
}

std::string KnownNames() {
  return text::Join(
      std::views::transform(Table(), [](const Setting& setting) { return setting.name; }));
}

}  // namespace

namespace {

// What the catalogue said about the model, checked against the level a session asks
// for. A model whose own list of words is published accepts only those words; a model
// that answers only with a level refuses `none` and `auto`. A model the catalogue
// listed nothing for accepts the word as written, as before.
std::string RefusedThinking(const model::ModelConstraints& constraints,
                            const std::string& level) {
  if (constraints.effort == model::ModelConstraints::Effort::kRequired &&
      (level == "none" || level == "auto")) {
    return "the model is answered only with a reasoning level; name one of the levels it lists";
  }
  if (!constraints.levels.empty()) {
    for (const std::string& word : constraints.levels) {
      if (word == level) return "";
    }
    std::string listed;
    for (const std::string& word : constraints.levels) listed += (listed.empty() ? "" : ", ") + word;
    return "the model lists reasoning levels (" + listed + "), not '" + level + "'";
  }
  return "";
}

}  // namespace

boost::json::value ParseSetting(const std::string& name, const boost::json::value& raw,
                                const model::ModelBinding& binding,
                                const model::ModelConstraints& constraints) {
  const Setting* setting = FindSetting(name);
  if (setting == nullptr) {
    throw std::system_error{session::errc::invalid_value, "Unknown setting '" + name + "': " + KnownNames()};
  }
  if (raw.is_null()) return boost::json::value{};
  boost::json::value value = setting->read(raw);
  if (name == "thinking" && value.is_string() &&
      model::RouteNamesKey(binding, "thinking")) {
    const std::string refused = RefusedThinking(constraints, boost::json::value_to<std::string>(value));
    if (!refused.empty()) {
      throw std::system_error{session::errc::invalid_value, refused};
    }
  }
  return value;
}

std::vector<SettingView> ViewSettings(const model::ModelBinding& agent_endpoint,
                                      const Overrides& overrides) {
  std::vector<SettingView> views;
  for (const Setting& setting : Table()) {
    SettingView view;
    view.name = setting.name;
    view.type = setting.type;
    view.agent_value = setting.agent_value(agent_endpoint);
    const auto it = overrides.find(setting.name);
    if (it != overrides.end() && !it->value().is_null()) {
      view.value = it->value();
      view.source = kSourceSession;
    } else {
      view.value = view.agent_value;
      view.source = kSourceAgent;
    }
    views.push_back(std::move(view));
  }
  return views;
}

InForce InForce::Resolve(const model::ModelBinding& agent_endpoint, const Overrides& overrides) {
  InForce in_force{agent_endpoint};
  for (const Setting& setting : Table()) {
    const auto it = overrides.find(setting.name);
    if (it == overrides.end() || it->value().is_null()) continue;
    setting.apply(in_force, it->value());
  }
  return in_force;
}

}  // namespace pu::session

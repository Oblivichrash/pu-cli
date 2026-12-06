// SPDX-License-Identifier: GPL-3.0-only
#include "pu/session/settings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <ranges>
#include <string_view>

#include "pu/core/base.hpp"
#include "pu/core/json.hpp"
#include "pu/core/text.hpp"

namespace pu::session {

namespace {

namespace json = pu::json;

using Reader = std::function<boost::json::value(const boost::json::value&)>;
using Writer = std::function<boost::json::value(const model::Endpoint&)>;
using Applier = std::function<void(InForce&, const boost::json::value&)>;

// One setting: its name, the type a page draws it as, how a value is read, what the agent's
// configuration supplies when the session has not overridden it, and what the override does to
// the value in force. The last one is here rather than in a switch beside the table, because a
// setting that is read and never applied is a knob that reports a number and changes nothing.
struct Setting {
  const char* name;
  const char* type;
  Reader read;
  Writer agent_value;
  Applier apply;
};

std::string ThinkingName(ThinkingLevel level) {
  return level == ThinkingLevel::kServerDefault ? std::string("auto") : ThinkingLevelName(level);
}

boost::json::value ReadThinking(const boost::json::value& raw) {
  const std::string name = raw.is_string() ? boost::json::value_to<std::string>(raw) : "";
  if (name == "auto" || name == "default") return boost::json::value{};  // clears the override
  const ThinkingLevel level = ParseThinkingLevel(name);
  if (name != "none" && level == ThinkingLevel::kServerDefault) {
    throw RequestRefused("Unknown thinking level: " + name + " (none, low, medium, high, auto)");
  }
  return boost::json::string(name);
}

boost::json::value ReadTemperature(const boost::json::value& raw) {
  double value = 0;
  if (raw.is_double()) {
    value = raw.as_double();
  } else if (raw.is_int64()) {
    value = static_cast<double>(raw.as_int64());
  } else {
    throw RequestRefused("temperature must be a number");
  }
  if (value < 0.0 || value > 2.0) throw RequestRefused("temperature must be between 0 and 2");
  return value;
}

boost::json::value ReadMaxTokens(const boost::json::value& raw) {
  if (!raw.is_int64()) throw RequestRefused("max_tokens must be a whole number");
  const auto value = raw.as_int64();
  if (value < 1 || value > 1000000) {
    throw RequestRefused("max_tokens must be between 1 and 1000000");
  }
  return value;
}

// The table. A row is the whole of adding a setting: the request parser, the view, the value
// in force and the applied value all read it.
const std::array<Setting, 3>& Table() {
  static const std::array<Setting, 3> kSettings{{
      {"thinking", "enum", &ReadThinking,
       [](const model::Endpoint& endpoint) {
         return boost::json::value(ThinkingName(endpoint.thinking));
       },
       [](InForce& in_force, const boost::json::value& value) {
         in_force.endpoint.thinking = ParseThinkingLevel(boost::json::value_to<std::string>(value));
       }},
      {"temperature", "float", &ReadTemperature,
       [](const model::Endpoint& endpoint) {
         return boost::json::value(static_cast<double>(endpoint.temperature));
       },
       [](InForce& in_force, const boost::json::value& value) {
         in_force.endpoint.temperature = value.is_double()
                                            ? static_cast<float>(value.as_double())
                                            : static_cast<float>(value.as_int64());
       }},
      {"max_tokens", "int", &ReadMaxTokens,
       [](const model::Endpoint& endpoint) {
         return endpoint.max_tokens ? boost::json::value(*endpoint.max_tokens) : boost::json::value();
       },
       [](InForce& in_force, const boost::json::value& value) {
         in_force.endpoint.max_tokens = static_cast<int>(value.as_int64());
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

boost::json::value ParseSetting(const std::string& name, const boost::json::value& raw) {
  const Setting* setting = FindSetting(name);
  if (setting == nullptr) {
    throw RequestRefused("Unknown setting '" + name + "': " + KnownNames());
  }
  if (raw.is_null()) return boost::json::value{};
  return setting->read(raw);
}

std::vector<SettingView> ViewSettings(const model::Endpoint& agent_endpoint,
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

InForce InForce::Resolve(const model::Endpoint& agent_endpoint, const Overrides& overrides) {
  InForce in_force{agent_endpoint};
  for (const Setting& setting : Table()) {
    const auto it = overrides.find(setting.name);
    if (it == overrides.end() || it->value().is_null()) continue;
    setting.apply(in_force, it->value());
  }
  return in_force;
}

}  // namespace pu::session

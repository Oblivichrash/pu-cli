// SPDX-License-Identifier: GPL-3.0-only
#include "pu/session/error.hpp"
#include <system_error>
#include "pu/session/session.hpp"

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
using Writer = std::function<boost::json::value(const products::ModelBinding&)>;
using Applier = std::function<void(InForce&, const boost::json::value&)>;

struct Setting {
  const char* name;
  const char* type;
  Reader read;
  Writer agent_value;
  Applier apply;
};

boost::json::value ReadReasoningEffort(const boost::json::value& raw) {
  if (!raw.is_string()) {
    throw std::system_error{session::errc::invalid_value,
                            "reasoning_effort must be a string"};
  }
  const std::string name = boost::json::value_to<std::string>(raw);
  if (name == "auto") return boost::json::value{};
  const std::optional<products::ReasoningEffort> effort = products::ParseReasoningEffort(name);
  if (!effort) {
    throw std::system_error{session::errc::invalid_value,
                            "unknown reasoning effort '" + name + "'"};
  }
  return boost::json::string(name);
}

boost::json::value ReadReasoningBudget(const boost::json::value& raw) {
  if (!raw.is_int64() || raw.as_int64() <= 0) {
    throw std::system_error{session::errc::invalid_value,
                            "reasoning_budget must be a positive whole number of tokens"};
  }
  return raw;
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

const std::array<Setting, 4>& Table() {
  static const std::array<Setting, 4> kSettings{{
      {"reasoning_effort", "enum", &ReadReasoningEffort,
       [](const products::ModelBinding& endpoint) {
         if (!endpoint.reasoning.effort) return boost::json::value("auto");
         return boost::json::value(
             std::string(products::ReasoningEffortName(*endpoint.reasoning.effort)));
       },
       [](InForce& in_force, const boost::json::value& value) {
         if (in_force.model_binding.Route().reasoning_control !=
             products::ReasoningControl::kEffort) {
           return;
         }
         if (value.is_null()) {
           in_force.model_binding.reasoning.effort.reset();
           return;
         }
         in_force.model_binding.reasoning.effort =
             products::ParseReasoningEffort(boost::json::value_to<std::string>(value));
       }},
      {"reasoning_budget", "int", &ReadReasoningBudget,
       [](const products::ModelBinding& endpoint) {
         if (!endpoint.reasoning.budget_tokens) return boost::json::value();
         return boost::json::value(*endpoint.reasoning.budget_tokens);
       },
       [](InForce& in_force, const boost::json::value& value) {
         if (in_force.model_binding.Route().reasoning_control !=
             products::ReasoningControl::kBudget) {
           return;
         }
         if (value.is_null()) {
           in_force.model_binding.reasoning.budget_tokens.reset();
           return;
         }
         in_force.model_binding.reasoning.budget_tokens =
             static_cast<int>(value.as_int64());
       }},
      {"temperature", "float", &ReadTemperature,
       [](const products::ModelBinding& endpoint) {
         if (!endpoint.temperature) return boost::json::value();
         return boost::json::value(static_cast<double>(*endpoint.temperature));
       },
       [](InForce& in_force, const boost::json::value& value) {
         in_force.model_binding.temperature = static_cast<float>(value.as_double());
       }},
      {"max_tokens", "int", &ReadMaxTokens,
       [](const products::ModelBinding& endpoint) {
         if (!endpoint.max_tokens) return boost::json::value();
         return boost::json::value(*endpoint.max_tokens);
       },
       [](InForce& in_force, const boost::json::value& value) {
         if (value.is_null()) {
           in_force.model_binding.max_tokens.reset();
           return;
         }
         in_force.model_binding.max_tokens = static_cast<int>(value.as_int64());
       }},
  }};
  return kSettings;
}

const Setting* FindSetting(const std::string& name) {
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

std::string RefusedReasoning(const products::ModelProfile& profile,
                              const std::optional<products::ReasoningEffort>& effort) {
  const products::ReasoningSupport* support = profile.reasoning ? &*profile.reasoning : nullptr;
  if (!support) return "";
  if (effort && *effort == products::ReasoningEffort::kOff && !support->can_disable) {
    return "the model does not allow reasoning to be turned off";
  }
  return "";
}

}  // namespace

boost::json::value ParseSetting(const std::string& name, const boost::json::value& raw,
                                const products::ModelBinding& binding,
                                const products::ModelProfile& profile) {
  const Setting* setting = FindSetting(name);
  if (setting == nullptr) {
    throw std::system_error{session::errc::invalid_value, "Unknown setting '" + name + "': " + KnownNames()};
  }
  const products::ReasoningControl control = binding.Route().reasoning_control;
  if (name == "reasoning_effort" && control != products::ReasoningControl::kEffort) {
    throw std::system_error{session::errc::invalid_value,
                            "this route does not carry a reasoning effort"};
  }
  if (name == "reasoning_budget" && control != products::ReasoningControl::kBudget) {
    throw std::system_error{session::errc::invalid_value,
                            "this route does not carry a reasoning budget"};
  }
  if (raw.is_null()) return boost::json::value{};
  boost::json::value value = setting->read(raw);
  if (name == "reasoning_effort") {
    std::optional<products::ReasoningEffort> effort;
    if (value.is_string()) {
      effort = products::ParseReasoningEffort(boost::json::value_to<std::string>(value));
    }
    const std::string refused = RefusedReasoning(profile, effort);
    if (!refused.empty()) {
      throw std::system_error{session::errc::invalid_value, refused};
    }
  }
  return value;
}

std::vector<SettingView> ViewSettings(const products::ModelBinding& agent_endpoint,
                                      const Overrides& overrides) {
  std::vector<SettingView> views;
  for (const Setting& setting : Table()) {
    if (std::string_view(setting.name) == "reasoning_effort" &&
        agent_endpoint.Route().reasoning_control != products::ReasoningControl::kEffort) {
      continue;
    }
    if (std::string_view(setting.name) == "reasoning_budget" &&
        agent_endpoint.Route().reasoning_control != products::ReasoningControl::kBudget) {
      continue;
    }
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

InForce InForce::Resolve(const products::ModelBinding& agent_endpoint, const Overrides& overrides) {
  InForce in_force{agent_endpoint};
  for (const Setting& setting : Table()) {
    const auto it = overrides.find(setting.name);
    if (it == overrides.end() || it->value().is_null()) continue;
    setting.apply(in_force, it->value());
  }
  return in_force;
}

}  // namespace pu::session

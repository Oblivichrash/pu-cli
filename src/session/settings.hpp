// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include <optional>
#include <string>
#include <vector>

#include <boost/json.hpp>

#include "pu/model/profile.hpp"
#include "pu/model/model_binding.hpp"
#include "pu/llm/llm_types.hpp"

namespace pu::session {

inline constexpr const char* kSourceSession = "session";
inline constexpr const char* kSourceAgent = "agent";

struct SettingView {
  std::string name;
  std::string type;
  boost::json::value value;
  std::string source;
  boost::json::value agent_value;
};

using Overrides = boost::json::object;

struct InForce {
  model::ModelBinding model_binding;

  static InForce Resolve(const model::ModelBinding& agent_endpoint,
                         const Overrides& overrides);
};

boost::json::value ParseSetting(const std::string& name, const boost::json::value& raw,
                                const model::ModelBinding& binding,
                                const model::ModelProfile& profile);

std::vector<SettingView> ViewSettings(const model::ModelBinding& agent_endpoint,
                                      const Overrides& overrides);

}  // namespace pu::session

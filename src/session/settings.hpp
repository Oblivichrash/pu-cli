// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include <optional>
#include <string>
#include <vector>

#include <boost/json.hpp>

#include "pu/products/profile.hpp"
#include "pu/products/model_binding.hpp"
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
  products::ModelBinding model_binding;

  static InForce Resolve(const products::ModelBinding& agent_endpoint,
                         const Overrides& overrides);
};

boost::json::value ParseSetting(const std::string& name, const boost::json::value& raw,
                                const products::ModelBinding& binding,
                                const products::ModelProfile& profile);

std::vector<SettingView> ViewSettings(const products::ModelBinding& agent_endpoint,
                                      const Overrides& overrides);

}  // namespace pu::session

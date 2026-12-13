// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/json.hpp>

#include <string>

namespace pu {

class AgentManager;

namespace config {

boost::json::value AgentAsJson(const AgentManager& agents);

std::string FormatAgent(const AgentManager& agents);

}  // namespace config
}  // namespace pu

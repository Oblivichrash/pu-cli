// SPDX-License-Identifier: GPL-3.0-only


#pragma once

#include <boost/json.hpp>

#include <string>

namespace pu {

class AgentManager;
struct AgentEntry;

namespace app {

struct AgentSummary {
  std::string name;
  std::string description;
  std::string vendor;
  std::string model;
};

AgentSummary SummarizeAgent(const AgentManager& agents);

boost::json::value AgentAsJson(const AgentSummary& agent);

std::string FormatAgent(const AgentSummary& agent);

}  // namespace app
}  // namespace pu

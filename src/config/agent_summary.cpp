// SPDX-License-Identifier: GPL-3.0-only
#include "pu/config/agent_summary.hpp"

#include <sstream>

#include "pu/config/agent_manager.hpp"
#include "pu/products/model_binding.hpp"
#include "pu/products/product.hpp"

namespace pu::config {
namespace {

struct AgentView {
  std::string name;
  std::string description;
  std::string product;
  std::string model;
};

AgentView ViewOf(const AgentManager& agents) {
  AgentView view;
  const std::vector<std::string> names = agents.AgentNames();
  if (names.empty()) return view;
  view.name = names.front();
  if (const config::AgentEntry* entry = agents.AgentConfig(view.name); entry != nullptr) {
    view.description = entry->description;
    view.product = products::ProductName(entry->model_binding.product);
    view.model = entry->model_binding.model;
  }
  return view;
}

}  // namespace

boost::json::value AgentAsJson(const AgentManager& agents) {
  const AgentView agent = ViewOf(agents);
  if (agent.name.empty()) return nullptr;
  return boost::json::value{{"name", agent.name},
                            {"description", agent.description},
                            {"product", agent.product},
                            {"model", agent.model}};
}

std::string FormatAgent(const AgentManager& agents) {
  const AgentView agent = ViewOf(agents);
  if (agent.name.empty()) return "No agent is configured.\n";

  std::ostringstream out;
  out << agent.name << "\n";
  if (!agent.description.empty()) out << "  " << agent.description << "\n";
  if (!agent.product.empty()) {
    out << "  " << agent.product;
    if (!agent.model.empty()) out << " / " << agent.model;
    out << "\n";
  }
  return out.str();
}

}  // namespace pu::config

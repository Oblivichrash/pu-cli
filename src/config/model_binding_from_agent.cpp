// SPDX-License-Identifier: GPL-3.0-only

#include "pu/config/error.hpp"
#include "pu/core/error.hpp"
#include "config/model_binding_from_agent.hpp"

#include <system_error>

#include <algorithm>
#include <stdexcept>
#include <string>

namespace pu::config {

namespace {

const AgentEntry& FindAgent(const AgentEntry& entry, const std::string& wanted) {
  if (entry.name != wanted) {
    throw std::system_error{config::errc::invalid_config,
                          "agent is not configured: " + wanted + "; configured: " + entry.name};
  }
  return entry;
}

}  // namespace

model::ModelBinding ModelBindingFromAgent(const std::string& vendor, const std::string& model,
                                const std::string& agent, const AgentEntry& entry) {
  if (!vendor.empty()) {
    model::ModelBinding endpoint = model::ModelBindingForVendor(vendor);
    if (!model.empty()) endpoint.model = model;
    return endpoint;
  }

  const std::string wanted = agent.empty() ? entry.name : agent;
  model::ModelBinding endpoint = FindAgent(entry, wanted).model_binding;
  if (!model.empty()) endpoint.model = model;
  return endpoint;
}

model::ModelBinding ModelBindingFromAgent(const std::string& vendor, const std::string& model,
                                const std::string& agent, const std::string& config_path) {
  return ModelBindingFromAgent(vendor, model, agent, LoadAgentConfig(config_path));
}

}  // namespace pu::config

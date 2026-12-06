// SPDX-License-Identifier: GPL-3.0-only
// The one rule a session-free tool follows to pick a vendor. Two binaries read a provider
// without a session, and a second copy of this rule is a second answer to "which vendor",
// which is the kind of drift that only shows up when the two disagree about a config file.

#include "pu/config/endpoint_from_agent.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace pu::config {

namespace {

// The entry a file names, with the message a caller needs: the name it does have, because a
// typo or a stale `--agent` is the only reason this branch runs in practice.
const AgentEntry& FindAgent(const AgentEntry& entry, const std::string& wanted) {
  if (entry.name != wanted) {
    throw std::runtime_error("agent is not configured: " + wanted + "; configured: " + entry.name);
  }
  return entry;
}

}  // namespace

model::Endpoint EndpointFromAgent(const std::string& vendor, const std::string& model,
                                const std::string& agent, const AgentEntry& entry) {
  if (!vendor.empty()) {
    model::Endpoint endpoint = model::EndpointForVendor(vendor);
    if (!model.empty()) endpoint.model = model;
    return endpoint;
  }

  const std::string wanted = agent.empty() ? entry.name : agent;
  // The entry's endpoint already carries the agent's model, so only an explicit `model`
  // overrides it, the way it does for a named vendor.
  model::Endpoint endpoint = FindAgent(entry, wanted).endpoint;
  if (!model.empty()) endpoint.model = model;
  return endpoint;
}

model::Endpoint EndpointFromAgent(const std::string& vendor, const std::string& model,
                                const std::string& agent, const std::string& config_path) {
  return EndpointFromAgent(vendor, model, agent, LoadAgentConfig(config_path));
}

}  // namespace pu::config

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <optional>
#include <string>

#include "pu/config/agents.hpp"
#include "pu/core/http_client.hpp"
#include "pu/products/model_binding.hpp"
#include "pu/products/profile.hpp"

namespace pu {

class AgentManager;

// Narrow contract exposed to CommandRouter: the commands a turn may issue
// (/model-binding, /agents, /models, /reasoning) and nothing else. Runtime
// implements this; CommandRouter depends on it, not on the whole Runtime.
class ICommandContext {
 public:
  virtual ~ICommandContext() = default;

  virtual AgentManager& Agents() = 0;
  virtual products::ModelBinding CurrentModelBinding() const = 0;
  virtual const config::AgentEntry* AgentConfig(const std::string& name) const = 0;
  virtual void SwitchAgent(const config::AgentEntry& agent) = 0;
  virtual void SwitchModelBinding(const products::ModelBinding& endpoint) = 0;
  virtual pu::http::HttpClient& Http() = 0;

  virtual std::optional<products::ReasoningEffort> CurrentReasoningEffort() const = 0;
  virtual std::optional<int> CurrentReasoningBudget() const = 0;
  virtual std::optional<products::ReasoningEffort> ReasoningEffortOverride() const = 0;
  virtual std::optional<int> ReasoningBudgetOverride() const = 0;
  virtual void SetReasoningEffort(std::optional<products::ReasoningEffort> effort) = 0;
  virtual void SetReasoningBudget(std::optional<int> budget_tokens) = 0;
};

}  // namespace pu

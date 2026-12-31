// SPDX-License-Identifier: GPL-3.0-only

// The resolved-binding half of `Runtime`: which endpoint, transcription and
// search settings the current agent and the user's overrides add up to, and the
// settings table the web page reads. Kept apart from runtime.cpp, which owns
// the lifetime and the turn loop.

#include "pu/core/json.hpp"
#include "pu/config/agent_manager.hpp"
#include "pu/config/agents.hpp"
#include "config/agent_reader.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/llm/protocol_spec.hpp"
#include "pu/products/route_adapter.hpp"
#include "pu/core/logging.hpp"
#include <spdlog/spdlog.h>
#include "pu/products/model_binding.hpp"
#include "pu/products/product.hpp"
#include "pu/runtime/runtime.hpp"
#include "runtime_impl.hpp"

#include <string>

namespace pu {

const config::AgentEntry& Runtime::ActiveAgent() const {
  return *impl_->agent_manager->AgentConfig(impl_->agent_manager->ActiveAgentName());
}

const config::AgentEntry* Runtime::AgentConfig(const std::string& name) const {
  return impl_->agent_manager->AgentConfig(name);
}

products::ModelBinding Runtime::ConfiguredModelBinding() const {
  return ActiveAgent().model_binding;
}

products::ModelBinding Runtime::CurrentModelBinding() const {
  const products::ModelBinding endpoint = ConfiguredModelBinding();
  if (!impl_->current_session) return endpoint;
  return session::InForce::Resolve(endpoint, Overrides()).model_binding;
}

const config::TranscriptionConfig& Runtime::CurrentTranscription() const {
  return ActiveAgent().transcription;
}

config::TranscriptionPatch Runtime::CurrentTranscriptionPatch() const {
  return config::ReadTranscriptionPatch(impl_->config_path, impl_->agent_manager->ActiveAgentName());
}

const config::WebSearchConfig& Runtime::CurrentWebSearch() const {
  return ActiveAgent().web_search;
}

config::WebSearchPatch Runtime::CurrentWebSearchPatch() const {
  return config::ReadWebSearchPatch(impl_->config_path, impl_->agent_manager->ActiveAgentName());
}

void Runtime::SetWebSearch(const config::WebSearchPatch& patch) {
  config::UpdateAgentWebSearch(impl_->config_path, patch);
  const std::string active = impl_->agent_manager->ActiveAgentName();
  std::vector<config::AgentEntry> entries;
  for (const auto& name : impl_->agent_manager->AgentNames()) {
    const config::AgentEntry* entry = impl_->agent_manager->AgentConfig(name);
    if (name == active) {
      config::AgentEntry switched = impl_->agent_loader->ReadAgent(impl_->config_path, "");
      entries.push_back(std::move(switched));
    } else {
      entries.push_back(*entry);
    }
  }
  impl_->agent_manager->LoadAgentConfigs(entries);
}

std::optional<products::ReasoningEffort> Runtime::CurrentReasoningEffort() const {
  return CurrentModelBinding().reasoning.effort;
}

std::optional<int> Runtime::CurrentReasoningBudget() const {
  return CurrentModelBinding().reasoning.budget_tokens;
}

const products::ModelProfile& Runtime::CurrentProfile() const {
  const products::ModelBinding endpoint = CurrentModelBinding();
  const std::string key = std::string(products::ProductName(endpoint.product)) + "\x1f" +
                          std::string(products::ProtocolName(endpoint.protocol)) + "\x1f" +
                          endpoint.address + "\x1f" + endpoint.model;
  std::lock_guard<std::mutex> lock(impl_->profile_mutex);
  if (impl_->profile.has_value() && impl_->profile_key == key) return *impl_->profile;

  products::ModelProfile read;
  try {
    for (const products::ModelEntry& entry : llm::ListModels(endpoint, *impl_->http_client)) {
      if (entry.id != endpoint.model) continue;
      read = products::ProfileOf(entry);
      break;
    }
  } catch (const std::exception& e) {
    spdlog::debug("catalogue unreadable for {}; model profile stays unstated: {}",
                  endpoint.model, e.what());
  }
  impl_->profile = std::move(read);
  impl_->profile_key = key;
  return *impl_->profile;
}

std::optional<int> Runtime::ContextWindow() const {
  return CurrentModelBinding().context_window;
}

std::optional<products::ReasoningEffort> Runtime::ReasoningEffortOverride() const {
  if (!impl_->current_session) return std::nullopt;
  std::lock_guard<std::mutex> lock(impl_->overrides_mutex);
  return impl_->current_session->Spec().ReasoningEffortOverride();
}

std::optional<int> Runtime::ReasoningBudgetOverride() const {
  if (!impl_->current_session) return std::nullopt;
  std::lock_guard<std::mutex> lock(impl_->overrides_mutex);
  return impl_->current_session->Spec().ReasoningBudgetOverride();
}

void Runtime::SetReasoningEffort(std::optional<products::ReasoningEffort> effort) {
  SetSetting("reasoning_effort",
             effort ? boost::json::value(std::string(products::ReasoningEffortName(*effort)))
                    : boost::json::value());
}

void Runtime::SetReasoningBudget(std::optional<int> budget_tokens) {
  SetSetting("reasoning_budget",
             budget_tokens ? boost::json::value(*budget_tokens) : boost::json::value());
}

session::Overrides Runtime::Overrides() const {
  if (!impl_->current_session) return session::Overrides{};
  std::lock_guard<std::mutex> lock(impl_->overrides_mutex);
  return impl_->current_session->Spec().overrides;
}

std::vector<session::SettingView> Runtime::Settings() const {
  return session::ViewSettings(ConfiguredModelBinding(), Overrides());
}

void Runtime::SetSetting(const std::string& name, const boost::json::value& raw) {
  const boost::json::value value =
      session::ParseSetting(name, raw, CurrentModelBinding(), CurrentProfile());
  {
    std::lock_guard<std::mutex> lock(impl_->overrides_mutex);
    auto& overrides = DefaultSession()->Spec().overrides;
    if (value.is_null()) {
      overrides.erase(name);
    } else {
      overrides[name] = value;
    }
  }
  SaveCurrentSession();
}

void Runtime::ClearSettings() {
  {
    std::lock_guard<std::mutex> lock(impl_->overrides_mutex);
    DefaultSession()->Spec().overrides.clear();
  }
  SaveCurrentSession();
}


}  // namespace pu

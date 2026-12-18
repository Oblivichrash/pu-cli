// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/model_check.hpp"
#include "pu/llm/llm_provider.hpp"
#include "pu/llm/llm_types.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/core/text.hpp"
#include "pu/model/profile.hpp"
#include "pu/model/model_binding.hpp"

#include <boost/json.hpp>

namespace pu::llm {

namespace {

constexpr int kProbeMaxTokens = 1;

ChatRequest ProbeRequest(std::span<const ChatMessage> history) {
  ChatRequest request(history, {});
  request.on_output = [](const OutputEvent&) {};
  return request;
}

std::string MissingLevelReason(const model::ModelProfile& profile) {
  std::string reason = "this model is answered only with a reasoning effort";
  if (profile.reasoning && !profile.reasoning->levels.empty()) {
    std::vector<std::string> levels;
    for (model::ReasoningEffort effort : profile.reasoning->levels) {
      levels.emplace_back(model::ReasoningEffortName(effort));
    }
    reason += " (" + text::Join(levels) + ")";
  }
  return reason;
}

}  // namespace

std::vector<ModelCheck> VerifyModels(const model::ModelBinding& cfg,
                                     const std::vector<model::ModelEntry>& models,
                                     std::shared_ptr<http::HttpClient> http) {
  std::vector<ModelCheck> checks;
  checks.reserve(models.size());

  ChatMessage ping;
  ping.role = kUserRole;
  ping.SetText("ping");
  const std::span<const ChatMessage> history(&ping, 1);

  for (const model::ModelEntry& entry : models) {
    ModelCheck check;
    check.model = entry.id;

    const model::ModelProfile profile = model::ProfileOf(entry);
    if (profile.reasoning && profile.reasoning->requires_level &&
        !cfg.reasoning.effort) {
      check.detail = MissingLevelReason(profile);
      checks.push_back(std::move(check));
      continue;
    }
    if (profile.reasoning && cfg.reasoning.effort == model::ReasoningEffort::kOff &&
        !profile.reasoning->can_disable) {
      check.detail = "this model does not allow reasoning to be turned off";
      checks.push_back(std::move(check));
      continue;
    }

    model::ModelBinding probe = cfg;
    probe.model = entry.id;
    probe.max_tokens = kProbeMaxTokens;

    try {
      std::unique_ptr<LLMProvider> provider = llm::CreateProvider(probe, http, profile);
      provider->Chat(ProbeRequest(history));
      check.answered = true;
    } catch (const std::exception& e) {
      check.detail = e.what();
    }

    checks.push_back(std::move(check));
  }

  return checks;
}

}  // namespace pu::llm

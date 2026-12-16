// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/model_check.hpp"
#include "pu/llm/llm_provider.hpp"
#include "pu/llm/llm_types.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/core/text.hpp"
#include "pu/model/constraints.hpp"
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

bool SendsNoLevel(const std::string& level) {
  return level == "none" || level == "auto";
}

std::string MissingLevelReason(const model::ModelConstraints& constraints,
                               const std::string& level) {
  std::string reason =
      level == "none"
          ? "this model is answered only with a reasoning level and this endpoint turns "
            "reasoning off; name one of the levels the model lists"
          : "this model is answered only with a reasoning level and this endpoint names "
            "none; name one of the levels the model lists";
  if (!constraints.levels.empty()) {
    reason += " (" + text::Join(constraints.levels) + ")";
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

    const model::ModelConstraints constraints = model::ConstraintsOf(entry);
    if (constraints.effort == model::ModelConstraints::Effort::kRequired &&
        SendsNoLevel(cfg.Thinking())) {
      check.detail = MissingLevelReason(constraints, cfg.Thinking());
      checks.push_back(std::move(check));
      continue;
    }

    model::ModelBinding probe = cfg;
    probe.model = entry.id;
    probe.max_tokens = kProbeMaxTokens;

    try {
      std::unique_ptr<LLMProvider> provider = llm::CreateProvider(probe, http);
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

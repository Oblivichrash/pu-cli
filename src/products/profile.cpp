// SPDX-License-Identifier: GPL-3.0-only
#include "pu/products/profile.hpp"

#include <algorithm>

namespace pu::products {

ModelProfile ProfileOf(const ModelEntry& entry) {
  ModelProfile profile;
  profile.images = entry.caps.supports_images;
  profile.max_input_tokens = entry.caps.max_input_tokens;
  profile.reasoning = entry.caps.reasoning;
  profile.supported_endpoints = entry.caps.supported_endpoints;
  profile.supports_tools = entry.caps.supports_tools;
  profile.supports_structured_output = entry.caps.supports_structured_output;
  profile.supports_thinking = entry.caps.supports_thinking;
  return profile;
}

CapabilityRefusal RefuseUnsupportedCapabilities(
    const ModelProfile& profile,
    const std::vector<pu::ToolDefinition>& tools,
    const std::optional<boost::json::value>& response_schema,
    const std::optional<ReasoningEffort>& reasoning_effort,
    const std::vector<pu::ContentBlock>& carried) {
  CapabilityRefusal refusal;

  if (profile.supports_tools == false && !tools.empty()) {
    refusal.refused = true;
    refusal.message = "this model does not advertise tool calls";
    return refusal;
  }

  if (profile.supports_structured_output == false && response_schema) {
    refusal.refused = true;
    refusal.message = "this model does not advertise structured output";
    return refusal;
  }

  if (profile.supports_thinking == false && reasoning_effort) {
    refusal.refused = true;
    refusal.message = "this model does not advertise reasoning";
    return refusal;
  }

  for (const pu::ContentBlock& block : carried) {
    if (block.kind == pu::BlockKind::kImage && profile.images == false) {
      refusal.refused = true;
      refusal.message = "this model does not advertise image input";
      return refusal;
    }
  }

  return refusal;
}

bool EndpointAdvertised(const ModelProfile& profile, std::string_view endpoint_path) {
  if (profile.supported_endpoints.empty()) return true;
  const std::string path(endpoint_path);
  return std::any_of(profile.supported_endpoints.begin(), profile.supported_endpoints.end(),
                     [&path](const std::string& ep) {
                       if (ep == path) return true;
                       if (ep == "/v1" + path) return true;
                       if (ep.size() > path.size() &&
                           ep.compare(ep.size() - path.size(), path.size(), path) == 0) {
                         return true;
                       }
                       return false;
                     });
}

}  // namespace pu::products

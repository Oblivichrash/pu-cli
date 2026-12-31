// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <boost/json.hpp>

#include "pu/core/content.hpp"
#include "pu/core/tool_types.hpp"
#include "pu/core/request_style.hpp"
#include "pu/products/model_listing.hpp"
#include "pu/products/reasoning.hpp"

namespace pu::products {

struct ModelProfile {
  std::optional<bool> images;
  std::optional<int> max_input_tokens;
  std::optional<ReasoningSupport> reasoning;
  std::vector<std::string> supported_endpoints;
  std::optional<bool> supports_tools;
  std::optional<bool> supports_structured_output;
  std::optional<bool> supports_thinking;
};

ModelProfile ProfileOf(const ModelEntry& entry);

// CapabilityRefusal names the first capability the turn needs that the model's
// catalogue profile does not advertise. Absent (unknown) is not a refusal.
struct CapabilityRefusal {
  bool refused = false;
  std::string message;
};

CapabilityRefusal RefuseUnsupportedCapabilities(
    const ModelProfile& profile,
    const std::vector<pu::ToolDefinition>& tools,
    const std::optional<boost::json::value>& response_schema,
    const std::optional<ReasoningEffort>& reasoning_effort,
    const std::vector<pu::ContentBlock>& carried);

// Mechanism: does the profile advertise this endpoint path? Absent (empty) is not a refusal.
bool EndpointAdvertised(const ModelProfile& profile, std::string_view endpoint_path);


}  // namespace pu::products

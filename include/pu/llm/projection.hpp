// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <boost/json.hpp>

#include "pu/products/product.hpp"
#include "pu/llm/llm_types.hpp"

namespace pu::llm {

enum class RoleNaming {
  kAsStored,
  kKnownRolesOnly,
};

enum class ToolArgumentsEncoding {
  kJsonObject,
  kJsonString,
};

enum class ProjectionFormat {
  kChatCompletionsBlocks,
  kOllamaNativeImages,
};

using PayloadLookup = std::function<std::string(const ContentBlock&)>;

struct ProviderCapabilities {
  RoleNaming role_naming = RoleNaming::kKnownRolesOnly;
  const char* reasoning_field = "reasoning_content";
  bool allows_content_with_tool_calls = true;
  ToolArgumentsEncoding tool_arguments = ToolArgumentsEncoding::kJsonObject;
  bool tool_calls_carry_type = false;
  bool sends_tool_name = false;
  bool omits_empty_tool_call_id = true;
  ProjectionFormat attachments = ProjectionFormat::kChatCompletionsBlocks;
};

// What one request echoes back to the product that produced it.
struct ReasoningEcho {
  bool echoes = false;
  std::optional<std::string_view> fallback{};
};

std::string ProjectReasoningText(const std::vector<const OutputBlock*>& blocks);

boost::json::value ProjectMessage(const ChatMessage& message,
                                  const ProviderCapabilities& capabilities,
                                  const PayloadLookup& lookup = {},
                                  const ReasoningEcho& echo = {});

boost::json::array ProjectMessages(std::span<const ChatMessage> history,
                                   const ProviderCapabilities& capabilities,
                                   const PayloadLookup& lookup = {},
                                   const ReasoningEcho& echo = {});

void ForEachReplyKeyAtPath(const boost::json::value& j, products::Protocol protocol,
                           const std::function<void(std::string_view path, std::string_view key)>&
                               on_key);

}  // namespace pu::llm

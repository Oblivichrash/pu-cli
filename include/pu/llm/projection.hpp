// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <functional>
#include <span>
#include <string_view>
#include <vector>

#include <boost/json.hpp>

#include "pu/model/vendor.hpp"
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

enum class ReasoningCarriage {
  kText,    // one string, blocks joined (OpenAI-compatible `reasoning_content`)
  kBlocks,  // one object per block (`{text, signature}`), for APIs that signed them
};

using model::AttachmentFormat;

using PayloadLookup = std::function<std::string(const ContentBlock&)>;

struct ProviderCapabilities {
  RoleNaming role_naming = RoleNaming::kKnownRolesOnly;
  bool echoes_reasoning = false;
  const char* reasoning_field = "reasoning_content";
  ReasoningCarriage reasoning_carriage = ReasoningCarriage::kText;
  bool allows_content_with_tool_calls = true;
  ToolArgumentsEncoding tool_arguments = ToolArgumentsEncoding::kJsonObject;
  bool tool_calls_carry_type = false;
  bool sends_tool_name = false;
  bool omits_empty_tool_call_id = true;
  AttachmentFormat attachments = AttachmentFormat::kChatCompletionsBlocks;
};

std::string ProjectReasoningText(const std::vector<ReasoningBlock>& blocks);

boost::json::value ProjectReasoning(const std::vector<ReasoningBlock>& blocks);

boost::json::value OllamaThinkValue(ThinkingLevel level);

boost::json::value ProjectMessage(const ChatMessage& message,
                                  const ProviderCapabilities& capabilities,
                                  const PayloadLookup& lookup = {});

boost::json::array ProjectMessages(std::span<const ChatMessage> history,
                                   const ProviderCapabilities& capabilities,
                                   const PayloadLookup& lookup = {});

void ForEachReplyKeyAtPath(const boost::json::value& j, model::Protocol protocol,
                           const std::function<void(std::string_view path, std::string_view key)>&
                               on_key);

}  // namespace pu::llm

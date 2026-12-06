// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>
#include <vector>

#include "pu/session/graph.hpp"
#include "pu/llm/llm_types.hpp"

namespace pu::session {

struct RequestInputs {
  std::string system_prompt;  // the agent's configured prompt
  std::string environment;    // generated context: OS, policy, guidelines
};

ChatMessage RenderMessage(const session::MessageNode& node, int position);

std::vector<ChatMessage> BuildRequestPath(const session::MessageGraph& graph,
                                          const RequestInputs& inputs);

}  // namespace pu::session

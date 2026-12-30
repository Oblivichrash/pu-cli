// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <filesystem>

#include "pu/config/agents.hpp"

namespace pu {

// Approximate token cost of the agent's built-in tool definitions.
// MCP tools connect at run time and are not counted.
std::size_t BuiltinToolDefinitionTokens(const config::AgentEntry& agent,
                                        const std::filesystem::path& workspace);

}  // namespace pu

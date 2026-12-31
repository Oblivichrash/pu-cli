// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <filesystem>

#include "pu/runtime/toolbox_context.hpp"

namespace pu {

class Toolbox;

namespace config {

struct AgentEntry;

}  // namespace pu::config

}  // namespace pu

namespace pu::app {

// MCP registration stays in Runtime::RebuildToolbox (needs live MCP clients);
// this is the only place that knows which concrete class backs each built-in tool.
void RegisterBuiltinTools(Toolbox& toolbox, runtime::ToolboxContext& ctx,
                          const config::AgentEntry& agent);

// Approximate token cost of the same built-in tool definitions `check` reports.
// MCP tools connect at run time and are not counted.
std::size_t BuiltinToolDefinitionTokens(const config::AgentEntry& agent,
                                        const std::filesystem::path& workspace);

}  // namespace pu::app

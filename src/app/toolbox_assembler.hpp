// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>

namespace pu {

class Toolbox;
class Runtime;

namespace config {

struct AgentEntry;

}  // namespace pu::config

}  // namespace pu

namespace pu::app {

// MCP registration stays in Runtime::RebuildToolbox (needs live MCP clients);
// this is the only place that knows which concrete class backs each built-in tool.
void RegisterBuiltinTools(Toolbox& toolbox, Runtime& runtime,
                          const config::AgentEntry& agent);

}  // namespace pu::app

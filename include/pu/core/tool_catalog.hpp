// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/json.hpp>
#include <string>
#include <vector>

#include "pu/core/tool_types.hpp"

namespace pu::core {

// Narrow contract the executor needs from a toolbox: advertise tool definitions
// and execute a named tool. Toolbox implements this; Executor depends on this
// interface, not on the whole Toolbox. It lives in `core` because the executor
// (runtime) asks for it and the toolbox (tools) implements it, so neither
// module can own it.
struct ToolCatalog {
  virtual ~ToolCatalog() = default;

  virtual std::vector<ToolDefinition> ToolDefinitions() const = 0;
  virtual std::string ExecuteTool(const std::string& name,
                                  const boost::json::value& args,
                                  ToolContext& ctx) = 0;
};

}  // namespace pu::core

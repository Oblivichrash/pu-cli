// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>

#include <boost/json.hpp>

#include "tools/tool.hpp"

namespace pu::tools {

// Precise text replacement tool: replaces the first occurrence of `old` with `new`
// in the file at `path`. Paths are relative to the agent's sandbox root; traversal
// outside the sandbox is refused. Mirrors the read_file / write_file safety contract.
class EditTool : public pu::Tool {
 public:
  std::string Name() const override;
  std::string Description() const override;
  boost::json::value ParametersSchema() const override;
  std::string Execute(const boost::json::value& args, pu::ToolContext& ctx) override;
};

}  // namespace pu::tools

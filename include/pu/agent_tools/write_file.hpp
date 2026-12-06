// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>

#include <boost/json.hpp>

#include "pu/agent_tools/tool.hpp"

namespace pu::agent_tools {

class WriteFileTool : public pu::Tool {
 public:
  std::string Name() const override;
  std::string Description() const override;
  boost::json::value ParametersSchema() const override;
  std::string Execute(const boost::json::value& args, pu::ToolContext& ctx) override;
};

}  // namespace pu::agent_tools

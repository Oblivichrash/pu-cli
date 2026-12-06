// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>

#include <boost/json.hpp>

#include "pu/agent_tools/tool.hpp"
#include "pu/paging/paging.hpp"

namespace pu::agent_tools {

class ReadFileTool : public pu::Tool {
 public:
  explicit ReadFileTool(paging::Pager& pager) : pager_(pager) {}

  std::string Name() const override;
  std::string Description() const override;
  boost::json::value ParametersSchema() const override;
  std::string Execute(const boost::json::value& args, pu::ToolContext& ctx) override;

 private:
  paging::Pager& pager_;
};

}  // namespace pu::agent_tools

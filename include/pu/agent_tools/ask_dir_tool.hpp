// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/core/cancel.hpp"
#include <filesystem>
#include <string>

#include <boost/json.hpp>


#include "pu/paging/paging.hpp"
#include "pu/agent_tools/delegation.hpp"
#include "pu/agent_tools/tool.hpp"

namespace pu::agent_tools {

class AskDirTool : public pu::Tool {
 public:
  AskDirTool(std::filesystem::path root, std::vector<std::string> allowed,
             paging::Pager* pager = nullptr, CancelToken cancel_token = nullptr);

  std::string Name() const override;
  std::string Description() const override;
  boost::json::value ParametersSchema() const override;
  std::string Execute(const boost::json::value& args, pu::ToolContext& ctx) override;

  void SetCancelToken(CancelToken token) { cancel_token_ = std::move(token); }

 private:
  std::string Answer(const std::string& target, const std::string& prompt,
                     const DelegationResult& result, pu::ToolContext& ctx);

  std::filesystem::path root_;
  std::vector<std::string> allowed_;
  paging::Pager* pager_ = nullptr;
  CancelToken cancel_token_;
};

}  // namespace pu::agent_tools

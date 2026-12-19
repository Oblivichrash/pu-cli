// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/core/cancellation.hpp"
#include <filesystem>
#include <string>
#include <vector>

#include <boost/json.hpp>


#include "pu/tools/paging.hpp"
#include "pu/tools/tool.hpp"

namespace pu::tools {

// A delegate named by the parent's `delegates` list is a directory beside this workspace,
// or an absolute path to a directory elsewhere. A relative path resolves under root_.
class AskDirTool : public pu::Tool {
 public:
  AskDirTool(std::filesystem::path root, std::vector<std::string> allowed,
             Pager* pager = nullptr, CancellationToken cancel_token = CancellationToken::None());

  std::string Name() const override;
  std::string Description() const override;
  boost::json::value ParametersSchema() const override;
  std::string Execute(const boost::json::value& args, pu::ToolContext& ctx) override;

  void SetCancellationToken(CancellationToken token) { cancel_token_ = std::move(token); }

 private:
  std::string Answer(const std::string& target, const std::string& prompt,
                     const DelegationResult& result, pu::ToolContext& ctx);

  std::filesystem::path root_;
  std::vector<std::string> allowed_;
  Pager* pager_ = nullptr;
  CancellationToken cancel_token_;
};

}  // namespace pu::tools

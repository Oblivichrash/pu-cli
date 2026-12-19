// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <string>

#include <boost/json.hpp>

#include "pu/tools/paging.hpp"
#include "pu/tools/tool.hpp"

namespace pu::tools {

class BashTool : public pu::Tool {
 public:
  BashTool(std::string sandbox_root, Pager& pager);

  std::string Name() const override;
  std::string Description() const override;
  boost::json::value ParametersSchema() const override;
  std::string Execute(const boost::json::value& args, pu::ToolContext& ctx) override;

 private:
  std::size_t PageLines(const boost::json::value& args) const;

  std::string SourceKey(const std::string& command) const;

  std::string PageResult(const Buffer& buffer, const Anchor& anchor,
                         std::size_t lines) const;

  std::string RunAndPage(const std::string& command, const Anchor& anchor,
                         std::size_t lines, const pu::ToolContext& ctx,
                         const std::string& approval_note);
  std::string ReadAt(const Cursor& cursor, std::size_t lines);

  std::string SearchStoredRun(std::string_view needle, std::size_t context,
                              std::size_t max_lines) const;

  std::string sandbox_root_;
  Pager& pager_;
};

}  // namespace pu::tools

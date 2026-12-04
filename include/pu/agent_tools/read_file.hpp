// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>

#include <boost/json.hpp>

#include "pu/agent_tools/tool.hpp"
#include "pu/paging/paging.hpp"

namespace pu::agent_tools {

// Opens a file into the conversation: a picture to look at, or a text file to read.
//
// The bytes never travel through the model. A picture is stored in the pager and the receipt
// names it, so the next request carries an image block rather than a base64 string the model
// had to write out and the harness had to parse back. A text file is read and returned as text,
// paged the way a command's output is -- the same store, the same bounds, the same cursors.
//
// That split is the whole tool: `kind` decides which half runs, and it is inferred from the
// file's own bytes rather than asked for, because a model that has to name a media type will
// name the wrong one.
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

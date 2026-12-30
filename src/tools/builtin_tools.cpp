// SPDX-License-Identifier: GPL-3.0-only
#include "pu/runtime/builtin_tools.hpp"

#include <boost/json.hpp>
#include <memory>
#include <utility>

#include "core/platform.hpp"
#include "tools/ask_dir_tool.hpp"
#include "tools/bash.hpp"
#include "tools/edit.hpp"
#include "tools/paging.hpp"
#include "tools/read_file.hpp"
#include "tools/toolbox.hpp"

namespace pu {

std::size_t BuiltinToolDefinitionTokens(const config::AgentEntry& agent,
                                        const std::filesystem::path& workspace) {
  tools::Pager pager;
  Toolbox box;
  const std::string sandbox =
      ResolveWorkspacePath(workspace, agent.security.sandbox_root.value_or(""))
          .string();
  if (config::EnablesTool(agent, "bash"))
    box.RegisterTool(std::make_unique<tools::BashTool>(sandbox, pager));
  if (config::EnablesTool(agent, "read_file"))
    box.RegisterTool(std::make_unique<tools::ReadFileTool>(pager));
  if (config::EnablesTool(agent, "edit"))
    box.RegisterTool(std::make_unique<tools::EditTool>());
  if (config::EnablesTool(agent, "ask_dir"))
    box.RegisterTool(std::make_unique<tools::AskDirTool>(
        workspace, agent.delegates, &pager));

  std::size_t chars = 0;
  for (const auto& def : box.ToolDefinitions()) {
    chars += boost::json::serialize(boost::json::value{
                                        {"name", def.name},
                                        {"description", def.description},
                                        {"parameters", def.parameters},
                                    })
                 .size();
  }
  return (chars + 3) / 4;
}

}  // namespace pu

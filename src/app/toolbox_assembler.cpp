// SPDX-License-Identifier: GPL-3.0-only
#include "app/toolbox_assembler.hpp"

#include "pu/core/platform.hpp"
#include "pu/config/agents.hpp"

#include <spdlog/spdlog.h>
#include <boost/json.hpp>
#include "pu/runtime/toolbox_context.hpp"
#include "tools/ask_dir_tool.hpp"
#include "tools/bash.hpp"
#include "tools/edit.hpp"
#include "tools/paging.hpp"
#include "tools/read_file.hpp"
#include "tools/toolbox.hpp"
#include "tools/voice/voice_tool.hpp"
#include "tools/web_search/web_search.hpp"

namespace pu::app {

void RegisterBuiltinTools(Toolbox& toolbox, runtime::ToolboxContext& ctx,
                          const config::AgentEntry& agent) {
  tools::Pager& pager = ctx.Pager();
  pager.SetBudget(agent.paging);
  pager.SetPayloadBudget(agent.payloads);

  if (config::EnablesTool(agent, "bash")) {
    toolbox.RegisterTool(std::make_unique<tools::BashTool>(
        ResolveWorkspacePath(ctx.WorkspaceRoot(),
                             agent.security.sandbox_root.value_or("")).string(),
        pager));
  }
  if (config::EnablesTool(agent, "read_file"))
    toolbox.RegisterTool(std::make_unique<tools::ReadFileTool>(pager));
  if (config::EnablesTool(agent, "edit"))
    toolbox.RegisterTool(std::make_unique<tools::EditTool>());
  if (config::EnablesTool(agent, "ask_dir") && !ctx.IsDelegated()) {
    toolbox.RegisterTool(std::make_unique<tools::AskDirTool>(
        ctx.WorkspaceRoot(), agent.delegates, &pager, ctx.TurnCancel()));
  }
  if (config::EnablesTool(agent, "web_search")) {
    if (agent.web_search.address.empty()) {
      spdlog::warn("web_search is enabled for agent '{}' but web_search.address is unset; "
                   "the tool will not be registered",
                   agent.name);
    } else {
      toolbox.RegisterTool(std::make_unique<tools::WebSearchTool>(
          agent.web_search.address, agent.web_search.path, agent.web_search.api_key,
          ctx.SharedHttp()));
    }
  }
  if (config::EnablesTool(agent, "speak")) {
    toolbox.RegisterTool(std::make_unique<tools::SpeakTool>(
        agent.model_binding, ctx.SharedHttp()));
  }
  if (config::EnablesTool(agent, "transcribe")) {
    toolbox.RegisterTool(std::make_unique<tools::TranscribeTool>(
        agent.model_binding, agent.transcription, ctx.SharedHttp()));
  }
}

namespace {

// Estimation context: definition schemas do not depend on live HTTP clients, a
// turn's cancellation token, or delegation state, so `check` can reuse the exact
// registration path without constructing a Runtime.
class ToolDefinitionContext : public runtime::ToolboxContext {
 public:
  explicit ToolDefinitionContext(std::filesystem::path workspace)
      : workspace_(std::move(workspace)) {}

  tools::Pager& Pager() override { return pager_; }
  std::filesystem::path WorkspaceRoot() const override { return workspace_; }
  bool IsDelegated() const override { return false; }
  CancellationToken TurnCancel() override { return CancellationToken::None(); }
  std::shared_ptr<pu::http::HttpClient> SharedHttp() override { return nullptr; }

 private:
  std::filesystem::path workspace_;
  tools::Pager pager_;
};

}  // namespace

std::size_t BuiltinToolDefinitionTokens(const config::AgentEntry& agent,
                                        const std::filesystem::path& workspace) {
  Toolbox box;
  ToolDefinitionContext ctx(workspace);
  RegisterBuiltinTools(box, ctx, agent);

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

}  // namespace pu::app

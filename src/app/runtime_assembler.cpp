// SPDX-License-Identifier: GPL-3.0-only
#include "app/runtime_assembler.hpp"

#include <utility>

#include "app/toolbox_assembler.hpp"
#include "pu/core/beast_http_client.hpp"
#include "pu/config/agent_loader.hpp"
#include "pu/config/agent_manager.hpp"
#include "pu/runtime/command_router.hpp"
#include "pu/runtime/executor.hpp"
#include "pu/runtime/runtime.hpp"
#include "tools/toolbox.hpp"

namespace pu::app {

std::unique_ptr<Runtime> BuildRuntime(Runtime::Options options) {
  auto runtime = std::make_unique<Runtime>(std::move(options));

  auto agent_manager = std::make_unique<AgentManager>();
  auto executor = std::make_unique<Executor>();
  auto http_client = std::make_shared<pu::http::BeastHttpClient>();
  auto toolbox = std::make_unique<pu::Toolbox>();

  // CommandRouter needs the Runtime as its command context; build Runtime first,
  // then hand the router in. CommandRouter holds ICommandContext, not Runtime,
  // so there is no include cycle.
  auto command_router = std::make_unique<CommandRouter>(*runtime);

  runtime->SetAgentManager(std::move(agent_manager));
  runtime->SetCommandRouter(std::move(command_router));
  runtime->SetExecutor(std::move(executor));
  runtime->SetHttpClient(std::move(http_client));
  runtime->SetToolbox(std::move(toolbox));
  runtime->SetBuiltinToolRegistrar(RegisterBuiltinTools);
  runtime->SetAgentLoader(config::MakeFileAgentLoader());

  return runtime;
}

}  // namespace pu::app

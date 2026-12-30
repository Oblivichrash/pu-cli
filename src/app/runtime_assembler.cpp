// SPDX-License-Identifier: GPL-3.0-only
#include "app/runtime_assembler.hpp"

#include <utility>

#include "core/beast_http_client.hpp"
#include "pu/config/agent_manager.hpp"
#include "pu/runtime/command_router.hpp"
#include "pu/runtime/executor.hpp"

namespace pu::app {

Runtime BuildRuntime(Runtime::Options options) {
  Runtime runtime(std::move(options));

  auto agent_manager = std::make_unique<AgentManager>();
  auto executor = std::make_unique<Executor>();
  auto http_client = std::make_shared<pu::http::BeastHttpClient>();

  // CommandRouter needs the Runtime as its command context; build Runtime first,
  // then hand the router in. CommandRouter holds ICommandContext, not Runtime,
  // so there is no include cycle.
  auto command_router = std::make_unique<CommandRouter>(runtime);

  runtime.SetAgentManager(std::move(agent_manager));
  runtime.SetCommandRouter(std::move(command_router));
  runtime.SetExecutor(std::move(executor));
  runtime.SetHttpClient(std::move(http_client));

  return runtime;
}

}  // namespace pu::app

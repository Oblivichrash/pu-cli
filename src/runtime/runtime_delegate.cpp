// SPDX-License-Identifier: GPL-3.0-only

// `Runtime::Delegate` answers one question in a child runtime rooted at another
// directory. It is the only entry point that constructs a second Runtime, so it
// lives apart from the turn loop that a single Runtime runs.

#include "pu/runtime/runtime.hpp"

#include "pu/config/agent_manager.hpp"
#include "pu/core/provider_error.hpp"
#include "pu/session/session.hpp"
#include "pu/core/beast_http_client.hpp"
#include "pu/core/json.hpp"
#include "pu/core/logging.hpp"
#include "pu/runtime/command_router.hpp"
#include "pu/runtime/executor.hpp"
#include "tools/toolbox.hpp"
#include "runtime_impl.hpp"

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>

namespace pu {

DelegationResult Runtime::Delegate(const Delegation& request) {
  DelegationResult result;

  if (!request.agent.empty()) {
    const bool path_like = request.agent == "." || request.agent == ".." ||
                           request.agent.find('/') != std::string::npos ||
                           request.agent.find('\\') != std::string::npos ||
                           std::filesystem::path(request.agent).is_absolute();
    if (path_like) {
      result.error = "a named delegate must be a child directory name, not a path: '" +
                     request.agent + "'";
      return result;
    }
  }

  const std::filesystem::path target =
      request.dir.empty()
          ? (request.agent.empty() ? impl_->workspace_root : impl_->workspace_root / request.agent)
          : request.dir;

  const std::filesystem::path table = target / ".pu" / "agents.json";
  std::error_code ec;
  if (!std::filesystem::exists(table, ec)) {
    result.error =
        "'" + target.string() +
        "' configures no agent: it has no .pu/agents.json. Write one with edit, in the "
        "shape of this workspace's own .pu/agents.json ({\"name\": \"<name>\", "
        "\"model_binding\": {\"product\": ..., \"model\": ...}}), then ask again.";
    return result;
  }

  if (!request.agent.empty()) {
    try {
      const config::AgentEntry child_config =
          impl_->agent_loader->ReadAgent(table.string(), request.agent);
      if (child_config.name != request.agent) {
        result.error = "configuration at " + table.string() + " describes '" + child_config.name +
                       "', not requested agent '" + request.agent + "'";
        return result;
      }
    } catch (const std::exception& e) {
      result.error = std::string("could not ask '") + target.string() + "': " + e.what();
      return result;
    }
  }

  try {
    Runtime::Options child_options{
        .workspace_root = target,
        .config_path = {},
        .default_agent = request.agent,
        .cancel_token = request.cancel_token,
        .deadline = request.timeout.count() > 0
                        ? std::chrono::steady_clock::now() + request.timeout
                        : std::chrono::steady_clock::time_point{},
        .ephemeral = true,
        .delegated = true,
    };
    Runtime child(std::move(child_options));

    auto child_agent_manager = std::make_unique<AgentManager>();
    auto child_executor = std::make_unique<Executor>();
    auto child_http_client = std::make_shared<pu::http::BeastHttpClient>();
    auto child_toolbox = std::make_unique<pu::Toolbox>();

    child.SetAgentManager(std::move(child_agent_manager));
    child.SetCommandRouter(std::make_unique<pu::CommandRouter>(child));
    child.SetExecutor(std::move(child_executor));
    child.SetHttpClient(std::move(child_http_client));
    child.SetToolbox(std::move(child_toolbox));

    child.Initialize();

    result.agent = child.impl_->agent_manager->ActiveAgentName();
    if (const config::AgentEntry* child_entry =
            child.impl_->agent_manager->AgentConfig(result.agent)) {
      result.model = child_entry->model_binding.model;
    }

    const ExecutionResult answered =
        child.ProcessInput(request.prompt, request.cancel_token);
    if (const auto session = child.DefaultSession()) {
      const session::SessionUsageTotal usage = session->Usage().Total();
      result.prompt_tokens = usage.usage.prompt_tokens;
      result.completion_tokens = usage.usage.completion_tokens;
      result.cached_tokens = usage.usage.cached_tokens;
      result.turns = usage.turns;
      result.cost = usage.usage.cost;
    }
    child.Shutdown();

    result.stopped = request.cancel_token.IsCancelled();
    if (result.stopped) {
      result.error = "'" + target.string() +
                     "' was still answering when the turn was stopped, so its answer was "
                     "dropped. Ask again if the answer is still wanted";
      return result;
    }
    if (child.impl_->turn_deadline != std::chrono::steady_clock::time_point{} &&
        std::chrono::steady_clock::now() >= child.impl_->turn_deadline) {
      result.error = "'" + target.string() + "' did not answer within " +
                     std::to_string(request.timeout.count()) +
                     "ms. Ask something smaller, or give it longer";
      return result;
    }

    if (answered.has_error) {
      result.error = answered.error_message.empty() ? answered.content : answered.error_message;
      return result;
    }
    if (answered.was_command) {
      result.error = "the question began with '/' and was read as a pu command, not a question: "
                     "'" + request.prompt +
                     "'. Reword it so it does not start with a slash";
      return result;
    }
    if (answered.content.empty()) {
      result.error = "'" + target.string() +
                     "' answered with nothing. Ask again in more specific terms, or ask "
                     "something smaller";
      return result;
    }
    result.answer = answered.content;
    return result;
  } catch (const std::exception& e) {
    result.error = std::string("could not ask '") + target.string() + "': " + e.what();
    return result;
  }
}

}  // namespace pu

// SPDX-License-Identifier: GPL-3.0-only
#include "pu/app/cli.hpp"

#include <iostream>
#include <optional>
#include <string>

#include "pu/config/agents.hpp"
#include "pu/model/endpoint.hpp"
#include "pu/runtime/runtime.hpp"
#include "pu/tools/models_command.hpp"

#include "app/cli_output.hpp"

namespace pu::cli {

int RunModels(const std::string& vendor, const std::string& model, ModelShape shape,
              const std::string& entry_id, bool verify, Runtime& runtime) {
  return WithInitializedRuntime(runtime, [&] {
    tools::ModelsOptions options;
    options.vendor = vendor;
    options.model = model;
    options.shape = static_cast<tools::ModelShape>(shape);
    options.entry_id = entry_id;
    options.verify = verify;

    std::optional<tools::AgentsSource> agents;
    if (shape == ModelShape::kEntry) {
      agents.emplace();
      agents->config_path = runtime.ConfigPath();
      agents->agent_name = runtime.ActiveAgent().name;
      agents->entry = config::FindRawAgentEntry(agents->config_path, agents->agent_name);
    }

    return static_cast<int>(tools::RunModels(
        options, ReadOnlyEndpoint(vendor, model, runtime),
                                                 runtime.Http(), runtime.SharedHttp(), agents));
  });
}

}  // namespace pu::cli

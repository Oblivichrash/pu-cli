// SPDX-License-Identifier: GPL-3.0-only
#include "pu/cli/cli.hpp"

#include <iostream>
#include <optional>
#include <string>

#include "pu/config/agents.hpp"
#include "pu/products/model_binding.hpp"
#include "pu/runtime/runtime.hpp"
#include "cli/models_command.hpp"

#include "cli/cli_output.hpp"

namespace pu::cli {

int RunModels(const std::string& product, const std::string& model, ModelShape shape,
              const std::string& entry_id, bool verify, Runtime& runtime) {
  return WithInitializedRuntime(runtime, [&] {
    cli::ModelsOptions options;
    options.product = product;
    options.model = model;
    options.shape = shape;
    options.entry_id = entry_id;
    options.verify = verify;

    return cli::RunModels(options, ReadOnlyModelBinding(product, model, runtime), runtime.Http(),
                            runtime.SharedHttp(), runtime.ConfigPath(),
                            runtime.ActiveAgent().name);
  });
}

}  // namespace pu::cli

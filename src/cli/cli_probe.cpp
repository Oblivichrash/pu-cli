// SPDX-License-Identifier: GPL-3.0-only
#include "pu/cli/cli.hpp"

#include <string>

#include "pu/products/model_binding.hpp"
#include "pu/runtime/runtime.hpp"

#include "cli/cli_output.hpp"

namespace pu::cli {

int RunProbe(const std::string& product, const std::string& model, const std::string& prompt,
             const std::string& out_dir, bool save, bool listing, Runtime& runtime) {
  return WithInitializedRuntime(runtime, [&] {
    cli::ProbeOptions options;
    options.product = product;
    options.model = model;
    options.prompt = prompt;
    options.out_dir = out_dir;
    options.save = save;
    options.listing = listing;
    return cli::RunProbe(options, ReadOnlyModelBinding(product, model, runtime), runtime.Http());
  });
}
}  // namespace pu::cli

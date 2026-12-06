// SPDX-License-Identifier: GPL-3.0-only
#include "pu/app/cli.hpp"

#include <string>

#include "pu/model/endpoint.hpp"
#include "pu/runtime/runtime.hpp"

#include "app/cli_output.hpp"

namespace pu::cli {

int RunProbe(const std::string& vendor, const std::string& model, const std::string& prompt,
             const std::string& out_dir, bool save, bool listing, Runtime& runtime) {
  return WithInitializedRuntime(runtime, [&] {
    tools::ProbeOptions options;
    options.vendor = vendor;
    options.model = model;
    options.prompt = prompt;
    options.out_dir = out_dir;
    options.save = save;
    options.listing = listing;
    return static_cast<int>(
        tools::RunProbe(options, ReadOnlyEndpoint(vendor, model, runtime), runtime.Http()));
  });
}
}  // namespace pu::cli

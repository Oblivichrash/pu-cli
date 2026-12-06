// SPDX-License-Identifier: GPL-3.0-only
#include "pu/app/cli.hpp"

#include "pu/core/platform.hpp"
#include "pu/model/vendor.hpp"

int main(int argc, char* argv[]) {
  pu::platform::SetupSignalHandler();

  pu::model::InstallVendorTable();

  return pu::cli::RunCommandLine(argc, argv);
}

// SPDX-License-Identifier: GPL-3.0-only
#include "cli/cli.hpp"

#include "pu/core/platform.hpp"

int main(int argc, char* argv[]) {
  pu::platform::SetupSignalHandler();

  return pu::cli::RunCommandLine(argc, argv);
}

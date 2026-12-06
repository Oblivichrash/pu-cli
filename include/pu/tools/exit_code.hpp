// SPDX-License-Identifier: GPL-3.0-only
#pragma once


namespace pu::tools {

enum class ExitCode : int {
  kOk = 0,
  kUsage = 1,
  kProvider = 2,
  kInterrupted = 4,
};

}  // namespace pu::tools

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

namespace pu {

// The status a command answers with. The five are the same for every command,
// and the numbers are the contract a caller reads.
enum class ExitCode : int {
  kOk = 0,
  kUsage = 1,
  kProvider = 2,
  kSandbox = 3,
  kInterrupted = 4,
};

}  // namespace pu

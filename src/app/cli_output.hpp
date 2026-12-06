// SPDX-License-Identifier: GPL-3.0-only
#ifndef PU_APP_CLI_OUTPUT_HPP
#define PU_APP_CLI_OUTPUT_HPP


#include "pu/app/cli.hpp"
#include "pu/runtime/executor.hpp"

namespace pu::cli::detail {
void PrintNotice(const ExecutionResult& result);

void PrintUsage(const ExecutionResult& result);

void PrintFailure(const ExecutionResult& result);

ExitCode ExitCodeForAsk(const ExecutionResult& result);

}  // namespace pu::cli::detail

#endif  // PU_APP_CLI_OUTPUT_HPP

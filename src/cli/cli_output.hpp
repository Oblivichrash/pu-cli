// SPDX-License-Identifier: GPL-3.0-only
#ifndef PU_APP_CLI_OUTPUT_HPP
#define PU_APP_CLI_OUTPUT_HPP


#include "pu/cli/cli.hpp"
#include "pu/runtime/executor.hpp"

#include <memory>

namespace pu::cli::detail {

class CliOutput {
 public:
  CliOutput();
  ~CliOutput();
  CliOutput(const CliOutput&);
  CliOutput& operator=(const CliOutput&);

  void operator()(const OutputEvent& event);
  void Finish();

 private:
  struct State;
  std::shared_ptr<State> state_;
};

void PrintNotice(const ExecutionResult& result);

void PrintUsage(const ExecutionResult& result);

void PrintFailure(const ExecutionResult& result);

int StatusForAsk(const ExecutionResult& result);

}  // namespace pu::cli::detail

#endif  // PU_APP_CLI_OUTPUT_HPP

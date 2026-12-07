// SPDX-License-Identifier: GPL-3.0-only
#include "app/cli_output.hpp"

#include "pu/error/map.hpp"

#include <iostream>
#include <sstream>
#include <string>

#include "pu/core/platform.hpp"
#include "pu/model/endpoint.hpp"
#include "pu/runtime/answer.hpp"
#include "pu/runtime/runtime.hpp"

namespace pu::cli::detail {

void PrintNotice(const ExecutionResult& result) {
  if (result.notice.empty()) return;
  if (result.was_streamed) std::cerr << "\n";
  std::cerr << result.notice << "\n";
}

void PrintUsage(const ExecutionResult& result) {
  if (!result.usage) return;
  const TokenUsage& usage = *result.usage;

  std::ostringstream line;
  line << "usage: " << usage.prompt_tokens << " prompt, " << usage.completion_tokens
       << " completion";
  if (usage.cached_tokens > 0) line << ", " << usage.cached_tokens << " cached";
  if (usage.total_tokens > 0) line << ", " << usage.total_tokens << " total";
  if (usage.cost) {
    line << ", " << usage.cost->amount;
    if (!usage.cost->unit.empty()) line << " " << usage.cost->unit;
  }
  if (result.rounds > 1) line << " over " << result.rounds << " provider calls";
  std::cerr << line.str() << "\n";
}

void PrintFailure(const ExecutionResult& result) { runtime::PrintFailure(result, std::cerr); }

ExitCode ExitCodeForAsk(const ExecutionResult& result) {
  if (platform::ShutdownRequested()) return ExitCode::kInterrupted;
  if (result.was_command) {
    return result.has_error ? ExitCode::kUsage : ExitCode::kOk;
  }
  if (result.only_unaskable_calls) return ExitCode::kUsage;
  if (result.only_blocked_calls) return ExitCode::kSandbox;
  if (!result.has_error) return ExitCode::kOk;
  // The turn failed for a reason of its own, and the code it failed with says whose fault that
  // was. Without one the answer is the provider's, which is what this has always reported.
  return result.error_code ? exit_code_for(result.error_code) : ExitCode::kProvider;
}

}  // namespace pu::cli::detail

namespace pu::cli {

model::Endpoint ReadOnlyEndpoint(const std::string& vendor, const std::string& model,
                               Runtime& runtime) {
  model::Endpoint endpoint =
      vendor.empty() ? runtime.CurrentEndpoint() : model::EndpointForVendor(vendor);
  if (!model.empty()) endpoint.model = model;
  return endpoint;
}

}  // namespace pu::cli

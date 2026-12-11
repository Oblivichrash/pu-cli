// SPDX-License-Identifier: GPL-3.0-only
#include "app/cli_output.hpp"

#include <iostream>
#include <sstream>
#include <string>

#include "pu/core/platform.hpp"
#include "pu/model/endpoint.hpp"
#include "pu/runtime/answer.hpp"
#include "pu/runtime/runtime.hpp"

#include "app/cli_status.hpp"

namespace pu::cli::detail {

void PrintNotice(const ExecutionResult& result) {
  if (result.notice.empty()) return;
  if (result.was_streamed) std::cerr << "\n";
  std::cerr << result.notice << "\n";
}

void PrintUsage(const ExecutionResult& result) {
  if (!result.usage && result.timing.total_ms == 0) return;

  std::ostringstream line;
  line << "usage:";
  if (result.usage) {
    const TokenUsage& usage = *result.usage;
    line << " " << usage.prompt_tokens << " prompt, " << usage.completion_tokens
         << " completion";
    if (usage.cached_tokens > 0) line << ", " << usage.cached_tokens << " cached";
    if (usage.total_tokens > 0) line << ", " << usage.total_tokens << " total";
    if (usage.cost) {
      line << ", " << usage.cost->amount;
      if (!usage.cost->unit.empty()) line << " " << usage.cost->unit;
    }
  }
  if (result.rounds > 1) line << " over " << result.rounds << " provider calls";
  if (result.timing.total_ms > 0) line << ", " << result.timing.total_ms << " ms";
  std::cerr << line.str() << "\n";
}

void PrintFailure(const ExecutionResult& result) { runtime::PrintFailure(result, std::cerr); }

int StatusForAsk(const ExecutionResult& result) {
  if (platform::ShutdownRequested()) return status::kInterrupted;
  if (result.was_command) {
    return result.has_error ? status::kUsage : status::kOk;
  }
  if (result.only_unaskable_calls) return status::kUsage;
  if (result.only_blocked_calls) return status::kSandbox;
  return result.has_error ? status::kProvider : status::kOk;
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

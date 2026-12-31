// SPDX-License-Identifier: GPL-3.0-only
#include "cli/cli_output.hpp"

#include <iostream>
#include <sstream>
#include <string>

#include "pu/core/error.hpp"
#include "pu/core/platform.hpp"
#include "pu/core/provider_error.hpp"
#include "pu/products/model_binding.hpp"
#include "runtime/answer.hpp"
#include "pu/runtime/runtime.hpp"

#include "cli/cli_status.hpp"

namespace pu::cli::detail {

struct CliOutput::State {
  bool reasoning_open = false;

  ~State() {
    if (reasoning_open) std::cerr << "\n";
  }
};

CliOutput::CliOutput() : state_(std::make_shared<State>()) {}
CliOutput::~CliOutput() { Finish(); }
CliOutput::CliOutput(const CliOutput&) = default;
CliOutput& CliOutput::operator=(const CliOutput&) = default;

void CliOutput::Finish() {
  if (!state_->reasoning_open) return;
  std::cerr << "\n";
  state_->reasoning_open = false;
}

void CliOutput::operator()(const OutputEvent& event) {
  switch (event.kind) {
    case OutputEvent::Kind::kText:
      if (state_->reasoning_open) {
        std::cerr << "\n";
        state_->reasoning_open = false;
      }
      if (!event.text.empty()) std::cout << event.text << std::flush;
      break;
    case OutputEvent::Kind::kReasoning:
      if (event.text.empty()) break;
      if (!state_->reasoning_open) {
        std::cerr << "\nreasoning:\n";
        state_->reasoning_open = true;
      }
      std::cerr << event.text << std::flush;
      break;
    case OutputEvent::Kind::kToolStart:
      if (state_->reasoning_open) {
        std::cerr << "\n";
        state_->reasoning_open = false;
      }
      std::cerr << "tool: " << event.tool.name << "..." << std::endl;
      break;
    case OutputEvent::Kind::kToolEnd:
      if (state_->reasoning_open) {
        std::cerr << "\n";
        state_->reasoning_open = false;
      }
      std::cerr << "tool: " << event.tool_name;
      if (!event.error.empty()) {
        std::cerr << " failed";
      } else {
        std::cerr << " done (" << event.duration_ms << " ms)";
      }
      std::cerr << std::endl;
      break;
  }
}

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
  if (!result.has_error) return status::kOk;
  // A refusal no retry mends is the invocation's fault, not the provider's: one this build
  // made before the request left -- an address it cannot read, a scheme it refuses -- and
  // one the product or the protocol cannot carry at all.
  if (result.error_code == core::errc::invalid_url ||
      result.error_code == core::errc::invalid_request ||
      result.error_code == core::provider_errc::not_supported) {
    return status::kUsage;
  }
  return status::kProvider;
}

}  // namespace pu::cli::detail

namespace pu::cli {

products::ModelBinding ReadOnlyModelBinding(const std::string& product, const std::string& model,
                               Runtime& runtime) {
  products::ModelBinding endpoint =
      product.empty() ? runtime.CurrentModelBinding() : products::ModelBindingForProduct(product);
  if (!model.empty()) endpoint.model = model;
  return endpoint;
}

}  // namespace pu::cli

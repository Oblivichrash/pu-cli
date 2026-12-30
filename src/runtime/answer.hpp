// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <ostream>
#include <string>

#include "pu/runtime/executor.hpp"

namespace pu::runtime {

inline void PrintAnswer(const ExecutionResult& result, std::ostream& out) {
  if (result.has_error) return;
  if (result.was_streamed) {
    out << "\n";
  } else if (!result.content.empty()) {
    out << result.content << "\n";
  } else if (!result.was_command) {
    out << "\n";
  }
}

inline void PrintFailure(const ExecutionResult& result, std::ostream& err) {
  if (!result.has_error) return;
  err << result.error_message << "\n";
}

}  // namespace pu::runtime

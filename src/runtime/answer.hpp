// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <iosfwd>

#include "pu/runtime/executor.hpp"

namespace pu::runtime {

void PrintAnswer(const ExecutionResult& result, std::ostream& out);

void PrintFailure(const ExecutionResult& result, std::ostream& err);

}  // namespace pu::runtime

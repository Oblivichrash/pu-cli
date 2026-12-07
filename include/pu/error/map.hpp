// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

#include "pu/error/classify.hpp"
#include "pu/error/condition.hpp"
#include "pu/error/exit_code.hpp"

namespace pu {

// The status a command answers with for a failure, and the status a route answers with.
// Both read the code, so no boundary decides one of these by hand and no test repeats one.
ExitCode exit_code_for(const std::error_code& code) noexcept;
unsigned http_status_for(const std::error_code& code) noexcept;

}  // namespace pu

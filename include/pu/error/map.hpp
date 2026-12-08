// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

#include "pu/error/exit_code.hpp"
#include "pu/http/error.hpp"
#include "pu/common/error.hpp"
#include "pu/config/error.hpp"
#include "pu/llm/error.hpp"
#include "pu/mcp/error.hpp"
#include "pu/net/error.hpp"
#include "pu/session/error.hpp"
#include "pu/serve/error.hpp"

namespace pu {

// The status a command answers with for a failure, and the status a route answers with.
// Both read the code's own identity: one switch per table, and no test repeats one.
ExitCode exit_code_for(const std::error_code& code) noexcept;
unsigned http_status_for(const std::error_code& code) noexcept;

}  // namespace pu

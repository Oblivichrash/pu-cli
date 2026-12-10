// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

#include "pu/error/exit_code.hpp"
namespace pu {

// The status a command answers with for a failure. HTTP status belongs to the serve
// boundary and is decided there by `pu::serve::status_for`.
ExitCode exit_code_for(const std::error_code& code) noexcept;

}  // namespace pu

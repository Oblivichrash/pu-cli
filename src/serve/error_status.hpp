// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::serve {

// The HTTP status a route answers with. This is a route decision: a code names what
// happened, and this boundary says what a client should hear for it.
unsigned status_for(const std::error_code& code) noexcept;

}  // namespace pu::serve

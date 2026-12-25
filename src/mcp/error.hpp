// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::mcp {

// MCP transport and protocol failures. Values start at 1.
enum class errc {
  not_connected = 1,
  request_timeout,
  malformed_reply,
  server_refused,
};

const std::error_category& category() noexcept;
std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::mcp

namespace std {
template <>
struct is_error_code_enum<pu::mcp::errc> : true_type {};
}  // namespace std

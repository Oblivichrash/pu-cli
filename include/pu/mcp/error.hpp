// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::mcp {

// What an MCP server can be to this process: not there, too slow, or answering something this
// protocol has no shape for.
//
// The category answers default_error_condition() with the code's own identity, so a code
// compares equal to its enumerator and to nothing else; there is no mapping to std::errc.
enum class errc {
  not_connected,
  request_timeout,
  malformed_reply,
};

const std::error_category& category() noexcept;
std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::mcp

namespace std {
template <>
struct is_error_code_enum<pu::mcp::errc> : true_type {};
}  // namespace std

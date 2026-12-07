// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

#include "pu/error/ranges.hpp"

namespace pu::mcp {

// What an MCP server can be to this process: not there, too slow, or answering something this
// protocol has no shape for.
enum class errc {
  not_connected,
  request_timeout,
  malformed_reply,
};

std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::mcp

namespace std {
template <>
struct is_error_code_enum<pu::mcp::errc> : true_type {};
}  // namespace std

namespace pu::mcp {
static_assert(static_cast<int>(errc::malformed_reply) < kRangeEnd - kMcpBase,
              "pu::mcp::errc outgrew its range; raise kRangeEnd");
}  // namespace pu::mcp

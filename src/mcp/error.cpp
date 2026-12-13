// SPDX-License-Identifier: GPL-3.0-only

#include "pu/mcp/error.hpp"

#include <string>

namespace pu::mcp {

namespace {

struct category_impl final : std::error_category {
  const char* name() const noexcept override { return "pu.mcp"; }

  std::string message(int v) const override {
    switch (static_cast<errc>(v)) {
      case errc::not_connected:
        return "the MCP server is not connected";
      case errc::request_timeout:
        return "the MCP server did not answer in time";
      case errc::malformed_reply:
        return "the MCP server answered something this protocol has no shape for";
      case errc::server_refused:
        return "the MCP server refused the request";
    }
    return "an unknown failure";
  }

};

const category_impl kCategory;

}  // namespace

const std::error_category& category() noexcept { return kCategory; }

std::error_code make_error_code(errc e) noexcept {
  return {static_cast<int>(e), kCategory};
}

}  // namespace pu::mcp

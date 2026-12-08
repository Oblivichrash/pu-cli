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
    }
    return "an unknown failure";
  }

  // The code's own identity. A code compares equal to its enumerator and to nothing else,
  // so `code == mcp::errc::request_timeout` holds without any cross-category table.
  std::error_condition default_error_condition(int v) const noexcept override {
    return {v, *this};
  }
};

const category_impl kCategory;

}  // namespace

const std::error_category& category() noexcept { return kCategory; }

std::error_code make_error_code(errc e) noexcept {
  return {static_cast<int>(e), kCategory};
}

}  // namespace pu::mcp

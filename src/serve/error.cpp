// SPDX-License-Identifier: GPL-3.0-only

#include "serve/error.hpp"

#include "pu/core/error.hpp"
#include "pu/core/provider_error.hpp"
#include "mcp/error.hpp"
#include "pu/session/error.hpp"

#include <boost/beast/core/error.hpp>

#include <string>

namespace pu::serve {

namespace {

struct category_impl final : std::error_category {
  const char* name() const noexcept override { return "pu.serve"; }

  std::string message(int v) const override {
    switch (static_cast<errc>(v)) {
      case errc::invalid_body:
        return "the body is not the shape this route reads";
      case errc::no_such_turn:
        return "the session never had that turn";
      case errc::no_active_session:
        return "no session is active; open one before asking for its state";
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

unsigned status_for(const std::error_code& code) noexcept {
  // Dispatch by error category so each module owns the codes it defines.
  // Serve-layer errors are client mistakes by default.
  if (code.category() == serve::category()) return 400;

  // Session errors are client mistakes by default.
  if (code.category() == session::category()) return 400;

  // Core errors are mostly client mistakes, with a few named exceptions.
  if (code.category() == core::category()) {
    switch (static_cast<core::errc>(code.value())) {
      case core::errc::sandbox_refused: return 403;
      case core::errc::timed_out: return 504;
      case core::errc::tls_failed: return 502;
      case core::errc::invalid_url: return 500;
      default: return 400;
    }
  }

  // LLM errors are upstream failures by default; not_supported is the exception.
  if (code.category() == core::provider_category()) {
    if (code == core::provider_errc::not_supported) return 501;
    return 502;
  }

  // MCP errors are upstream failures by default; request_timeout is the exception.
  if (code.category() == mcp::category()) {
    if (code == mcp::errc::request_timeout) return 504;
    return 502;
  }

  // Config errors are server faults.
  if (code.category() == config::category()) return 500;

  // Standard-library errors.
  if (code.category() == std::generic_category()) {
    if (code == std::errc::timed_out) return 504;
    if (code == std::errc::connection_refused || code.value() == 111) return 502;
    return 500;
  }

  // A timeout raised by Beast/asio keeps its own code and still means a gateway timeout.
  if (code == boost::system::error_code(boost::beast::error::timeout)) return 504;

  // A foreign category: anything not recognised above is treated as the wire answering.
  return 502;
}

}  // namespace pu::serve

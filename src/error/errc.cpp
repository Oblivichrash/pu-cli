// SPDX-License-Identifier: GPL-3.0-only
#include "pu/error/errc.hpp"

#include "pu/error/condition.hpp"
#include "pu/error/ranges.hpp"
#include "pu/llm/error.hpp"
#include "pu/mcp/error.hpp"
#include "pu/net/error.hpp"
#include "pu/serve/error.hpp"

#include <string>
#include <system_error>

namespace pu {

namespace {

struct category_impl final : std::error_category {
  const char* name() const noexcept override { return "pu"; }

  std::string message(int v) const override {
    switch (v) {
      case static_cast<int>(errc::invalid_config):
        return "the configuration is wrong";
      case static_cast<int>(errc::invalid_request):
        return "the request cannot be served";
      case static_cast<int>(errc::invalid_url):
        return "the URL is malformed";
      case static_cast<int>(errc::invalid_json):
        return "the body is not JSON";
      case static_cast<int>(errc::not_supported):
        return "this is not supported";
      case static_cast<int>(errc::io_failure):
        return "a file could not be read or written";
      case static_cast<int>(errc::sandbox_refused):
        return "the sandbox refused the call";
      case static_cast<int>(errc::cancelled):
        return "the request was cancelled";
      case static_cast<int>(errc::interrupted):
        return "a person stopped it";

      case kNetBase + static_cast<int>(net::errc::unreachable):
        return "the provider could not be reached";
      case kNetBase + static_cast<int>(net::errc::timed_out):
        return "the provider did not answer in time";
      case kNetBase + static_cast<int>(net::errc::tls_failed):
        return "the TLS handshake failed";

      case kLlmBase + static_cast<int>(llm::errc::provider_refused):
        return "the provider refused the request";
      case kLlmBase + static_cast<int>(llm::errc::provider_unavailable):
        return "the provider is unavailable";
      case kLlmBase + static_cast<int>(llm::errc::rate_limited):
        return "the provider is rate limiting";
      case kLlmBase + static_cast<int>(llm::errc::bad_response):
        return "the provider answered something unreadable";

      case kServeBase + static_cast<int>(serve::errc::invalid_body):
        return "the body is not the shape this route reads";
      case kServeBase + static_cast<int>(serve::errc::unknown_protocol):
        return "no such protocol";
      case kServeBase + static_cast<int>(serve::errc::unknown_vendor):
        return "no such vendor";
      case kServeBase + static_cast<int>(serve::errc::no_such_turn):
        return "no such turn";

      case kMcpBase + static_cast<int>(mcp::errc::not_connected):
        return "the MCP server is not connected";
      case kMcpBase + static_cast<int>(mcp::errc::request_timeout):
        return "the MCP server did not answer in time";
      case kMcpBase + static_cast<int>(mcp::errc::malformed_reply):
        return "the MCP server answered something unreadable";
    }
    return "an unknown error";
  }

  // The one place that says which condition an error belongs to, across every namespace's
  // range. Every call site asks a condition rather than naming an error, so this is the only
  // list to keep true -- and adding a namespace costs nothing here.
  bool equivalent(int v, const std::error_condition& c) const noexcept override {
    const errc e = static_cast<errc>(v);
    // A condition from another category is answered by what this error means in the standard's
    // currency, so `code() == std::errc::timed_out` holds without the caller knowing `pu`.
    if (&c.category() != &condition_category()) return generic_for(v) == c;

    switch (static_cast<condition>(c.value())) {
      case condition::transient:
        return v == kNetBase + static_cast<int>(net::errc::unreachable) ||
               v == kNetBase + static_cast<int>(net::errc::timed_out) ||
               v == kLlmBase + static_cast<int>(llm::errc::provider_unavailable) ||
               v == kLlmBase + static_cast<int>(llm::errc::rate_limited);
      case condition::caller_fault:
        // What this project names and a route names is the caller's to fix; what the network,
        // a provider or an MCP server does is not.
        return (v < kNetBase && e != errc::sandbox_refused && e != errc::cancelled &&
                e != errc::interrupted) ||
               (v >= kServeBase && v < kMcpBase);
      case condition::provider_fault:
        return v >= kNetBase && v < kServeBase || v >= kMcpBase;
      case condition::sandbox_refused:
        return e == errc::sandbox_refused;
      case condition::stopped:
        return e == errc::cancelled || e == errc::interrupted;
    }
    return false;
  }

  std::error_condition default_error_condition(int v) const noexcept override {
    return generic_for(v);
  }

  // The way out to code that does not know this project, and the answer this category gives to
  // a std::errc condition. One table, so the two can never disagree.
  std::error_condition generic_for(int v) const noexcept {
    switch (v) {
      case static_cast<int>(errc::invalid_config):
      case static_cast<int>(errc::invalid_request):
      case static_cast<int>(errc::invalid_url):
      case kServeBase + static_cast<int>(serve::errc::invalid_body):
      case kServeBase + static_cast<int>(serve::errc::unknown_protocol):
      case kServeBase + static_cast<int>(serve::errc::unknown_vendor):
      case kServeBase + static_cast<int>(serve::errc::no_such_turn):
        return std::errc::invalid_argument;
      case static_cast<int>(errc::invalid_json):
        return std::errc::illegal_byte_sequence;
      case static_cast<int>(errc::not_supported):
        return std::errc::function_not_supported;
      case static_cast<int>(errc::io_failure):
        return std::errc::io_error;
      case static_cast<int>(errc::sandbox_refused):
        return std::errc::permission_denied;
      case static_cast<int>(errc::cancelled):
      case static_cast<int>(errc::interrupted):
        return std::errc::operation_canceled;
      case kNetBase + static_cast<int>(net::errc::unreachable):
      case kMcpBase + static_cast<int>(mcp::errc::not_connected):
        return std::errc::host_unreachable;
      case kNetBase + static_cast<int>(net::errc::timed_out):
      case kMcpBase + static_cast<int>(mcp::errc::request_timeout):
        return std::errc::timed_out;
      case kNetBase + static_cast<int>(net::errc::tls_failed):
        return std::errc::protocol_error;
      case kLlmBase + static_cast<int>(llm::errc::provider_refused):
      case kLlmBase + static_cast<int>(llm::errc::bad_response):
      case kMcpBase + static_cast<int>(mcp::errc::malformed_reply):
        return std::errc::protocol_error;
      case kLlmBase + static_cast<int>(llm::errc::provider_unavailable):
        return std::errc::not_connected;
      case kLlmBase + static_cast<int>(llm::errc::rate_limited):
        return std::errc::resource_unavailable_try_again;
    }
    return {v, *this};
  }
};

const category_impl kCategory;

}  // namespace

const std::error_category& category() noexcept { return kCategory; }

std::error_code make_error_code(errc e) noexcept {
  return {kCoreBase + static_cast<int>(e), kCategory};
}

namespace net {
std::error_code make_error_code(errc e) noexcept {
  return {kNetBase + static_cast<int>(e), category()};
}
}  // namespace net

namespace llm {
std::error_code make_error_code(errc e) noexcept {
  return {kLlmBase + static_cast<int>(e), category()};
}
}  // namespace llm

namespace serve {
std::error_code make_error_code(errc e) noexcept {
  return {kServeBase + static_cast<int>(e), category()};
}
}  // namespace serve

namespace mcp {
std::error_code make_error_code(errc e) noexcept {
  return {kMcpBase + static_cast<int>(e), category()};
}
}  // namespace mcp

}  // namespace pu

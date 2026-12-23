// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/http_error.hpp"

#include <string>

namespace pu::http {

class HttpErrorCategory final : public std::error_category {
 public:
  const char* name() const noexcept override { return "pu.http"; }

  std::string message(int ev) const noexcept override {
    switch (static_cast<errc>(ev)) {
      case errc::continue_request: return "Continue";
      case errc::switching_protocols: return "Switching Protocols";
      case errc::processing: return "Processing";
      case errc::ok: return "OK";
      case errc::created: return "Created";
      case errc::accepted: return "Accepted";
      case errc::no_content: return "No Content";
      case errc::multiple_choices: return "Multiple Choices";
      case errc::moved_permanently: return "Moved Permanently";
      case errc::found: return "Found";
      case errc::not_modified: return "Not Modified";
      case errc::bad_request: return "Bad Request";
      case errc::unauthorized: return "Unauthorized";
      case errc::payment_required: return "Payment Required";
      case errc::forbidden: return "Forbidden";
      case errc::not_found: return "Not Found";
      case errc::method_not_allowed: return "Method Not Allowed";
      case errc::request_timeout: return "Request Timeout";
      case errc::conflict: return "Conflict";
      case errc::gone: return "Gone";
      case errc::length_required: return "Length Required";
      case errc::precondition_failed: return "Precondition Failed";
      case errc::payload_too_large: return "Payload Too Large";
      case errc::uri_too_long: return "URI Too Long";
      case errc::unsupported_media_type: return "Unsupported Media Type";
      case errc::range_not_satisfiable: return "Range Not Satisfiable";
      case errc::expectation_failed: return "Expectation Failed";
      case errc::too_many_requests: return "Too Many Requests";
      case errc::internal_server_error: return "Internal Server Error";
      case errc::not_implemented: return "Not Implemented";
      case errc::bad_gateway: return "Bad Gateway";
      case errc::service_unavailable: return "Service Unavailable";
      case errc::gateway_timeout: return "Gateway Timeout";
      case errc::http_version_not_supported: return "HTTP Version Not Supported";
      default: return "Unknown HTTP status " + std::to_string(ev);
    }
  }

  std::error_condition default_error_condition(int ev) const noexcept override {
    return std::error_condition(ev, *this);
  }
};

const std::error_category& category() noexcept {
  static const HttpErrorCategory instance;
  return instance;
}

std::error_code make_error_code(errc e) noexcept {
  return std::error_code(static_cast<int>(e), category());
}

}  // namespace pu::http

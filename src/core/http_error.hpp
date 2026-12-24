// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::http {

// Each HTTP status is its own error code value. No runtime classification needed.
// The category is the identity; catchers switch on the exact status or use
// category() for range checks (e.g., all 5xx).
enum class errc : int {
  // 1xx Informational
  continue_request = 100,
  switching_protocols = 101,
  processing = 102,

  // 2xx Success
  ok = 200,
  created = 201,
  accepted = 202,
  no_content = 204,

  // 3xx Redirection
  multiple_choices = 300,
  moved_permanently = 301,
  found = 302,
  not_modified = 304,

  // 4xx Client Error
  bad_request = 400,
  unauthorized = 401,
  payment_required = 402,
  forbidden = 403,
  not_found = 404,
  method_not_allowed = 405,
  request_timeout = 408,
  conflict = 409,
  gone = 410,
  length_required = 411,
  precondition_failed = 412,
  payload_too_large = 413,
  uri_too_long = 414,
  unsupported_media_type = 415,
  range_not_satisfiable = 416,
  expectation_failed = 417,
  too_many_requests = 429,

  // 5xx Server Error
  internal_server_error = 500,
  not_implemented = 501,
  bad_gateway = 502,
  service_unavailable = 503,
  gateway_timeout = 504,
  http_version_not_supported = 505,
};

const std::error_category& category() noexcept;
std::error_code make_error_code(errc e) noexcept;

}  // namespace pu::http

namespace std {
template <>
struct is_error_code_enum<pu::http::errc> : true_type {};
}  // namespace std

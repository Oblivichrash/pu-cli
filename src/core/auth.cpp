// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/auth.hpp"

#include "pu/core/http_client.hpp"

namespace pu::core {

AuthSpec BearerAuth() {
  return AuthSpec{.scheme = AuthScheme::kBearer, .header = {}, .extra_headers = {}};
}

AuthSpec AnthropicAuth() {
  return AuthSpec{.scheme = AuthScheme::kHeader,
                  .header = "x-api-key",
                  .extra_headers = {"anthropic-version: 2023-06-01"}};
}

std::vector<std::string> AuthHeaders(const AuthSpec& spec, std::string_view api_key) {
  std::vector<std::string> headers;
  if (spec.scheme == AuthScheme::kBearer) {
    if (!api_key.empty()) headers.push_back(http::BearerHeader(std::string(api_key)));
  } else if (!api_key.empty()) {
    headers.push_back(spec.header + ": " + std::string(api_key));
  }
  headers.insert(headers.end(), spec.extra_headers.begin(), spec.extra_headers.end());
  return headers;
}

}  // namespace pu::core

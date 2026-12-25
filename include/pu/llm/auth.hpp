// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace pu::llm {

enum class AuthScheme {
  kBearer,
  kHeader,
};

struct AuthSpec {
  AuthScheme scheme = AuthScheme::kBearer;
  std::string header;
  std::vector<std::string> extra_headers;
};

AuthSpec BearerAuth();
AuthSpec AnthropicAuth();

std::vector<std::string> AuthHeaders(const AuthSpec& spec, std::string_view api_key);

}  // namespace pu::llm

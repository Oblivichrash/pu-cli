// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace pu::core {

// Headers an endpoint's route contributes to one request. `llm` builds the
// request and `products` says what the route's headers are, so the shape sits
// below both.
struct RequestStyle {
  std::vector<std::string> static_headers;
  std::vector<std::string> (*turn_headers)(std::string_view conversation_id) = nullptr;
  std::string conversation_id;

  std::vector<std::string> Headers() const {
    std::vector<std::string> headers = static_headers;
    if (turn_headers != nullptr) {
      const std::vector<std::string> turn = turn_headers(conversation_id);
      headers.insert(headers.end(), turn.begin(), turn.end());
    }
    return headers;
  }
};

}  // namespace pu::core

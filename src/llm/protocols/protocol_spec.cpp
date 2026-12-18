// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/protocol_spec.hpp"

#include <array>

namespace pu::llm {

std::string ProbeBodyJson(boost::json::value body) { return boost::json::serialize(body); }

boost::json::value ProbeMessages(std::string_view prompt) {
  return boost::json::array{
      boost::json::value{{"role", "user"}, {"content", std::string(prompt)}},
  };
}

constexpr int kProtocolSpecRows = 4;
static_assert(kProtocolSpecRows == products::kProtocolCount,
              "a protocol without a protocol shape reads its reply as nothing");

std::span<const ProtocolSpec> ProtocolSpecs() {
  static const std::array<ProtocolSpec, kProtocolSpecRows> rows = {
      ChatCompletionsSpec(),
      OllamaNativeSpec(),
      MessagesSpec(),
      ResponsesSpec(),
  };
  return rows;
}

}  // namespace pu::llm

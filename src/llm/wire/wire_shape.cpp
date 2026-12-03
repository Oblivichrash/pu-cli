// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/wire_shape.hpp"

#include <array>

#include <array>

namespace pu::llm {

std::string ProbeBodyJson(boost::json::value body) { return boost::json::serialize(body); }

boost::json::value ProbeMessages(std::string_view prompt) {
  return boost::json::array{
      boost::json::value{{"role", "user"}, {"content", std::string(prompt)}},
  };
}

// One row per wire, in enum order. The array takes its size from these initialisers, so a wire
// added to `WireProtocol` without a row here leaves the two counts unequal and the assert
// fails, rather than the value indexing past the table. It is built on first use rather than
// at load, because another translation unit's table of products is itself built at load and
// one static reaching for another is the order this avoids having to know.
constexpr int kWireRows = 4;
static_assert(kWireRows == model::kWireProtocolCount,
              "a protocol without a wire shape reads its reply as nothing");

std::span<const WireShape> Wires() {
  static const std::array<WireShape, kWireRows> rows = {
      OpenAIWire(),
      OllamaWire(),
      AnthropicWire(),
      ResponsesWire(),
  };
  return rows;
}

}  // namespace pu::llm

// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/protocol_spec.hpp"

#include "pu/core/json.hpp"

#include <array>

#include <spdlog/spdlog.h>

namespace pu::llm {

std::string ProbeBodyJson(boost::json::value body) { return boost::json::serialize(body); }

void ReadReportedCost(const boost::json::value& usage, const products::Billing& billing,
                      TokenUsage& counted) {
  if (billing.kind != products::BillingKind::kReported || billing.field.empty()) return;
  if (!json::HasKey(usage, billing.field)) return;
  const boost::json::value& price = usage.at(billing.field);
  if (!price.is_number()) {
    spdlog::warn("usage.{} is not a number; the price it carries is unread",
                 std::string(billing.field));
    return;
  }
  counted.cost.Add(Cost{price.to_number<double>(), std::string(billing.unit)});
}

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

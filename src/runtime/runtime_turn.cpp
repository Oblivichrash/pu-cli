// SPDX-License-Identifier: GPL-3.0-only
#include "runtime_turn.hpp"

#include "pu/products/route_adapter.hpp"
#include "pu/session/session.hpp"

#include <memory>
#include <variant>

namespace pu::runtime::detail {

std::string ContinuationFingerprint(const products::ModelBinding& endpoint) {
  return std::string(products::ProductName(endpoint.product)) + "|" +
         std::string(products::ProtocolName(endpoint.protocol)) + "|" + endpoint.model + "|" +
         endpoint.address;
}

void RecordTurnUsage(Session& session, const ExecutionResult& result,
                     const products::ModelBinding& endpoint) {
  std::string last_assistant;
  for (const session::MessageNode* node : session.Messages().Chain()) {
    if (std::holds_alternative<session::AssistantPayload>(node->payload)) last_assistant = node->id;
  }
  if (last_assistant.empty()) return;

  session::TurnUsage usage;
  usage.node_id = last_assistant;
  usage.duration_ms = result.timing.total_ms;
  usage.rounds = result.rounds;
  if (result.usage) {
    usage.prompt_tokens = result.usage->prompt_tokens;
    usage.completion_tokens = result.usage->completion_tokens;
    usage.total_tokens = result.usage->total_tokens;
    usage.cached_tokens = result.usage->cached_tokens;
    usage.reasoning_tokens = result.usage->reasoning_tokens;
    usage.cost = result.usage->cost;
  }
  if (!usage.cost && result.usage) {
    if (std::shared_ptr<products::RouteAdapter> adapter =
            products::RouteAdapterFor(endpoint.product, endpoint.protocol)) {
      usage.cost = adapter->CalculateCost(*result.usage);
    }
  }
  usage.unread = result.unread;
  usage.binding.agent = session.Spec().agent_name;
  usage.binding.product = products::ProductName(endpoint.product);
  usage.binding.protocol = products::ProtocolName(endpoint.protocol);
  usage.binding.address = endpoint.address;
  usage.binding.model = result.model;
  session.Usage().Record(usage);
}

}  // namespace pu::runtime::detail

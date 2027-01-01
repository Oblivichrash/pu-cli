// SPDX-License-Identifier: GPL-3.0-only
#include "runtime_turn.hpp"

#include "pu/session/session.hpp"

namespace pu::runtime::detail {

std::string ContinuationFingerprint(const products::ModelBinding& endpoint) {
  return std::string(products::ProductName(endpoint.product)) + "|" +
         std::string(products::ProtocolName(endpoint.protocol)) + "|" + endpoint.model + "|" +
         endpoint.address;
}

void RecordTurnUsage(Session& session, const ExecutionResult& result,
                     const products::ModelBinding& endpoint) {
  // The row belongs to the node this turn answered on. A turn that appended none spent
  // nothing this ledger can point at, and guessing from the chain would overwrite the
  // row the turn before left behind.
  if (result.node_id.empty()) return;

  session::TurnUsage usage;
  usage.node_id = result.node_id;
  usage.duration_ms = result.timing.total_ms;
  usage.rounds = result.rounds;
  if (result.usage) {
    usage.prompt_tokens = result.usage->prompt_tokens;
    usage.request_tokens = result.request_tokens;
    usage.completion_tokens = result.usage->completion_tokens;
    usage.total_tokens = result.usage->total_tokens;
    usage.cached_tokens = result.usage->cached_tokens;
    usage.reasoning_tokens = result.usage->reasoning_tokens;
    usage.cost = result.usage->cost;
  }
  usage.unread = result.unread;
  usage.binding.agent = session.Spec().agent_name;
  usage.binding.product = products::ProductName(endpoint.product);
  usage.binding.protocol = products::ProtocolName(endpoint.protocol);
  usage.binding.address = endpoint.address;
  // The name the model answered under is the configured one when the reply did not carry it.
  usage.binding.model = result.model.empty() ? endpoint.model : result.model;
  session.Usage().Record(usage);
}

}  // namespace pu::runtime::detail

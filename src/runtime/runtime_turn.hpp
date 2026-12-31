// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// Turn bookkeeping shared by the runtime translation units that answer a turn
// and the one that delegates one. Both need to stamp the same continuation
// fingerprint and record the same usage row, so the two live in
// `runtime_turn.cpp` and are declared here.

#include "pu/products/model_binding.hpp"
#include "pu/runtime/executor.hpp"
#include "pu/session/session.hpp"

#include <string>

namespace pu::runtime::detail {

// Identifies the route a conversation is continuing on, so server-side state
// held for one route is not replayed to another.
std::string ContinuationFingerprint(const products::ModelBinding& endpoint);

// Writes one usage row for the assistant node the turn ended on.
void RecordTurnUsage(Session& session, const ExecutionResult& result,
                     const products::ModelBinding& endpoint);

}  // namespace pu::runtime::detail

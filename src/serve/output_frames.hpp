// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/json.hpp>

#include "pu/llm/llm_types.hpp"

namespace pu::serve::detail {

// The one frame vocabulary used by live WebSocket events, turn snapshots, and
// history replay. Keeping block identity and fields here prevents live and
// replay from drifting apart.
boost::json::object outputBlockStartFrame(const OutputBlock& block);
boost::json::object outputEventToolStartFrame(const OutputEvent& event);
boost::json::object outputEventToolEndFrame(const OutputEvent& event);

boost::json::object outputBlockToUi(const OutputBlock& block);

}  // namespace pu::serve::detail

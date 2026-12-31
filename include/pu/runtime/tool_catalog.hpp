// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// `ToolCatalog` is the contract between the executor (runtime) and the toolbox
// (tools), so it lives in `core`; runtime callers keep their spelling.
#include "pu/core/tool_catalog.hpp"

namespace pu::runtime {

using core::ToolCatalog;

}  // namespace pu::runtime

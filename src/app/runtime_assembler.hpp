// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/runtime/runtime.hpp"

namespace pu::app {

// Assembles one Runtime with all of its collaborators. This is the only place
// that knows which concrete classes back each interface, so swapping a mock or
// a different HTTP client touches one file, not every main() and serve entry.
Runtime BuildRuntime(Runtime::Options options);

}  // namespace pu::app

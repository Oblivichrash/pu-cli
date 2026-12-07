// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <atomic>
#include <memory>

namespace pu {

// The flag a turn and the person who stopped it share.
using CancelToken = std::shared_ptr<std::atomic<bool>>;

}  // namespace pu

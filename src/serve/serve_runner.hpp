// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstdint>
#include <string_view>

namespace pu {

class Runtime;

namespace serve {

// Run one server for the runtime's single session. The CLI owns no part of the
// server lifecycle.
int RunServer(std::string_view bind_address, std::uint16_t port, Runtime& runtime);

}  // namespace serve
}  // namespace pu

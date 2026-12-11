// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cerrno>
#include <string>
#include <system_error>

namespace pu::config {

// The suffix a failed OS call adds to its words: ": " plus what the OS said, or nothing
// when it said nothing. A stream reports only that it failed; the reason -- not there, not
// readable, no space -- is the OS's, and it is the reader's only clue to which of them
// happened.
inline std::string OsReason() {
  if (errno == 0) return {};
  return ": " + std::generic_category().message(errno);
}

}  // namespace pu::config

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

namespace pu {

// The value each namespace's errc is numbered from. An error_code inside one category is
// compared as an integer, so two ranges that overlap would make `llm::errc::a == net::errc::b`
// true for a pair that means nothing -- and say so without a word. These are the only place
// the ranges are stated, and each enum asserts it fits its own.
inline constexpr int kCoreBase = 0;
inline constexpr int kNetBase = 100;
inline constexpr int kLlmBase = 200;
inline constexpr int kServeBase = 300;
inline constexpr int kMcpBase = 400;

// The shared end of the ranges: the last one, so nothing follows it.
inline constexpr int kRangeEnd = kMcpBase + 100;

}  // namespace pu

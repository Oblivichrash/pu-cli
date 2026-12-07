// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu {

// What a caller should do next. This is what std::error_condition is for: a predicate that
// holds across categories, so `e.code() == condition::transient` is answered by the category
// of the code rather than by an if-chain at every call site.
//
// Four of these are the exit statuses, so `exit_code_for` is a lookup rather than a second
// opinion. `transient` is the one that is not an exit status: a 429 is both provider_fault
// (the command exits 2) and transient (the retry loop tries again).
//
// `message()` says what to do, not what broke -- the identity of the failure already says what
// broke. A caller reading the status and a caller reading the words are told the same thing.
enum class condition {
  transient,
  caller_fault,
  provider_fault,
  sandbox_refused,
  stopped,
};

const std::error_category& condition_category() noexcept;

std::error_condition make_error_condition(condition c) noexcept;

}  // namespace pu

namespace std {
template <>
struct is_error_condition_enum<pu::condition> : true_type {};
}  // namespace std

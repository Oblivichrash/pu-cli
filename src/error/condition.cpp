// SPDX-License-Identifier: GPL-3.0-only
#include "pu/error/condition.hpp"

#include <string>
#include <system_error>

namespace pu {

namespace {

struct condition_category_impl final : std::error_category {
  const char* name() const noexcept override { return "pu.condition"; }

  // What to do, not what broke: the identity of the failure already says what broke, and a
  // caller reading the exit status and a caller reading these words are told the same thing.
  std::string message(int v) const override {
    switch (static_cast<condition>(v)) {
      case condition::transient:
        return "retrying may succeed";
      case condition::caller_fault:
        return "the invocation or the configuration is wrong; fix it, a retry cannot help";
      case condition::provider_fault:
        return "the provider refused or could not be reached; a retry may work";
      case condition::sandbox_refused:
        return "the sandbox refused the call; change the command or the policy";
      case condition::stopped:
        return "a person stopped it; neither a retry nor a fix applies";
    }
    return "an unknown condition";
  }
};

const condition_category_impl kConditionCategory;

}  // namespace

const std::error_category& condition_category() noexcept { return kConditionCategory; }

std::error_condition make_error_condition(condition c) noexcept {
  return {static_cast<int>(c), kConditionCategory};
}

}  // namespace pu

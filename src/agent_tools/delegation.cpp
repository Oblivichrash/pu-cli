// SPDX-License-Identifier: GPL-3.0-only
#include "pu/agent_tools/delegation.hpp"

namespace pu {

#if defined(__GNUC__) || defined(__clang__)
__attribute__((weak))
#endif
#if !defined(_MSC_VER)
DelegationResult RunDelegatedTurn(const Delegation& request) {
  (void)request;  // nothing here reads the question: no turn is run to ask it.
  DelegationResult result;
  result.error = "a delegated turn cannot run here: this build links the tools without the "
                 "runtime that carries one out";
  return result;
}
#endif  // !defined(_MSC_VER)

}  // namespace pu

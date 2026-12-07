// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include "pu/core/cancel.hpp"
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>


#include "pu/session/usage.hpp"

namespace pu {

struct Delegation {
  std::string agent;            // empty: the asking agent itself
  std::filesystem::path dir;    // empty: the asking runtime's workspace
  std::string prompt;

  CancelToken cancel_token;

  std::chrono::milliseconds timeout{0};
};

struct DelegationResult {
  std::string answer;
  std::string error;                 // non-empty when the turn did not answer
  session::SessionUsageTotal usage;  // what that turn cost, in its own account
  bool stopped = false;
};

DelegationResult RunDelegatedTurn(const Delegation& request);

}  // namespace pu

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "pu/config/security_policy.hpp"

namespace pu::agent_tools {

enum class Risk { kSafe, kNeutral, kApproval, kDangerous };

struct Assessment {
  Risk risk = Risk::kSafe;
  std::string reason;  // why, when the reason is what the model needs to hear
};

Assessment Assess(std::string_view command, const config::SecurityPolicy* policy);

bool MatchesAnyPattern(std::string_view command, const std::vector<std::string>& patterns);

}  // namespace pu::agent_tools
